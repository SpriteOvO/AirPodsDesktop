//
// AirPodsDesktop - AirPods Desktop User Experience Enhancement Program.
// Copyright (C) 2021-2022 SpriteOvO
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//

#include "Update.h"

#include <array>
#include <filesystem>
#include <optional>

#include <QCryptographicHash>
#include <QFile>
#include <QRegularExpression>
#include <QUrl>
#include <QProcess>
#include <QTemporaryDir>
#include <QDesktopServices>

#include <cpr/cpr.h>
#include <nlohmann/json.hpp>

#include <Config.h>
#include "../Assert.h"
#include "../Logger.h"
#include "Settings.h"

using json = nlohmann::json;

constexpr auto kDownloadDirPrefix = CONFIG_PROGRAM_NAME "-update-";

namespace Core::Update {

// TODO: Write a test for this function
QVersionNumber ToVersionNumber(QString str)
{
    // If "v1.2.3", set to "1.2.3"
    if (str.size() >= 2 && str.at(0).toLower() == 'v' && str.at(1).isNumber()) {
        str = str.remove(0, 1);
    }
    return QVersionNumber::fromString(str);
}

namespace Details {

namespace {

QString ParseChangeLog(const QString &body)
{
    // Two things this has to tolerate, both present in real release bodies:
    //   - decoration between the hashes and the words, e.g. "## :scroll: Change log"
    //   - CRLF, since bodies authored in the GitHub web UI use it and `$` asserts only
    //     before the `\n`, so an unconsumed `\r` would fail the match
    static const QRegularExpression heading{
        R"((?im)^#{1,6}[ \t]+.*?(?:change[ \t]*log|what's[ \t]+changed)[ \t\r]*$)"};

    const auto headingMatch = heading.match(body);
    if (!headingMatch.hasMatch()) {
        return {};
    }

    auto changeLog = body.mid(headingMatch.capturedEnd()).trimmed();
    int endPosition = changeLog.indexOf("\r\n\r\n");
    if (endPosition == -1) {
        endPosition = changeLog.indexOf("\n\n");
    }

    if (endPosition != -1) {
        changeLog = changeLog.left(endPosition);
    }
    return changeLog.trimmed();
}

QString ParseSha256Digest(const json &asset)
{
    if (!asset.contains("digest") || !asset["digest"].is_string()) {
        return {};
    }

    const auto digest = QString::fromStdString(asset["digest"].get<std::string>());
    constexpr auto prefix = "sha256:";
    if (!digest.startsWith(prefix, Qt::CaseInsensitive)) {
        return {};
    }

    const auto hash = digest.mid(QString{prefix}.size());
    if (hash.size() != 64) {
        return {};
    }

    for (const auto character : hash) {
        const bool isHex = character.isDigit() ||
                           (character.toLower() >= QChar{'a'} && character.toLower() <= QChar{'f'});
        if (!isHex) {
            return {};
        }
    }
    return hash.toLower();
}

} // namespace

bool IsCompatibleInstallerAsset(const QString &fileName, const QString &systemName)
{
    if (QFileInfo{fileName}.suffix().compare(QStringLiteral("exe"), Qt::CaseInsensitive) != 0) {
        return false;
    }

    // CPack emits names ending in -win64. The legacy updater searches for win32, so the bridge
    // deliberately uses -win32-bridge without also containing win64.
    const auto architectureMarker = QStringLiteral("-") + systemName.toLower();
    const auto baseName = QFileInfo{fileName}.completeBaseName().toLower();
    return baseName.endsWith(architectureMarker) ||
           baseName.contains(architectureMarker + QStringLiteral("-"));
}

std::optional<ReleaseInfo> ParseSingleReleaseResponse(const std::string &text)
{
    try {
        const auto root = json::parse(text);

        auto tag = QString::fromStdString(root["tag_name"].get<std::string>());
        auto body = QString::fromStdString(root["body"].get<std::string>());
        auto url = QString::fromStdString(root["html_url"].get<std::string>());

        // Check url
        const auto expectedReleaseUrlPrefix = QString{Config::UrlReleases} + "/";
        if (!url.startsWith(expectedReleaseUrlPrefix)) {
            LOG(Warn, "ParseSRResponse: 'html_url' invalid. content: {}", url);
            return std::nullopt;
        }

        // Check body
        QString changeLog;
        if (body.isEmpty()) {
            LOG(Warn, "ParseSRResponse: 'body' is empty.");
        }
        else {
            changeLog = ParseChangeLog(body);
            if (changeLog.isEmpty()) {
                LOG(Warn, "ParseSRResponse: Find change log block failed. body: {}", body);
            }
        }

        ReleaseInfo info;

        info.version = ToVersionNumber(tag);
        info.url = std::move(url);
        info.changeLog = std::move(changeLog);
        info.isPreRelease = root["prerelease"].get<bool>();

        for (const auto &asset : root["assets"]) {

            auto fileName = QString::fromStdString(asset["name"].get<std::string>());
            auto fileSize = asset["size"].get<size_t>();
            auto downloadUrl = asset["browser_download_url"].get<std::string>();
            auto sha256 = ParseSha256Digest(asset);

            if (fileName.isEmpty() || fileSize == 0 || downloadUrl.empty()) {
                LOG(Warn, "ParseSRResponse: Asset json fields value is empty. Continue.");
                continue;
            }

            // Check url
            const std::string expectedDownloadUrlPrefix =
                std::string{Config::UrlReleases} + "/download/";
            if (downloadUrl.find(expectedDownloadUrlPrefix) != 0) {
                LOG(Warn,
                    "ParseSRResponse: 'browser_download_url' invalid. Continue. content: '{}'",
                    downloadUrl);
                continue;
            }

            LOG(Info, "ParseSRResponse: Asset name: '{}', size: {}, downloadUrl: '{}'.", fileName,
                fileSize, downloadUrl);

#if !defined APD_OS_WIN
    #error "Need to port."
#endif
            // AirPodsDesktop-x.x.x-win64.exe
            //
            if (!IsCompatibleInstallerAsset(fileName, CONFIG_CPACK_SYSTEM_NAME)) {
                LOG(Warn, "ParseSRResponse: Asset platform is mismatched. Continue.");
                continue;
            }

            info.fileName = std::move(fileName);
            info.downloadUrl = std::move(downloadUrl);
            info.fileSize = fileSize;
            info.sha256 = std::move(sha256);

            if (info.sha256.isEmpty()) {
                LOG(Warn, "ParseSRResponse: Asset does not contain a valid SHA-256 digest.");
            }

            LOG(Info, "ParseSRResponse: Found matching file.");
            break;
        }

        return info;
    }
    catch (const json::exception &ex) {
        LOG(Warn, "ParseSRResponse: json parse failed. what: '{}', text: '{}'", ex.what(), text);
        return std::nullopt;
    }
}

std::optional<ReleaseInfo> ParseMultipleReleasesResponseFirst(const std::string &text)
{
    try {
        const auto root = json::parse(text);
        if (!root.is_array() || root.empty()) {
            LOG(Warn, "ParseMRResponse: response does not contain any releases.");
            return std::nullopt;
        }
        auto optInfo = ParseSingleReleaseResponse(root.front().dump());
        if (!optInfo.has_value()) {
            LOG(Warn, "One release info parsing failed.");
            return std::nullopt;
        }
        return optInfo.value();
    }
    catch (json::exception &ex) {
        LOG(Warn, "ParseMRResponse: json parse failed. what: '{}', text: '{}'", ex.what(), text);
        return std::nullopt;
    }
}

bool IsPortableInstallation(const QDir &applicationDir)
{
    // Only the NSIS installer writes this file; the portable ZIP does not contain it.
    return !applicationDir.exists("Uninstall.exe");
}

std::ofstream OpenFileForDownload(const QString &filePath)
{
    // A narrow path is read in the ANSI code page, which breaks user names with umlauts.
    return std::ofstream{std::filesystem::path{filePath.toStdWString()}, std::ios::binary};
}

bool VerifyFileSha256(const QString &filePath, const QString &expectedSha256)
{
    if (expectedSha256.size() != 64) {
        return false;
    }

    QFile file{filePath};
    if (!file.open(QIODevice::ReadOnly)) {
        LOG(Warn, "VerifyFileSha256: Unable to open '{}'. error: '{}'", filePath,
            file.errorString());
        return false;
    }

    QCryptographicHash hash{QCryptographicHash::Sha256};
    if (!hash.addData(&file)) {
        LOG(Warn, "VerifyFileSha256: Unable to read '{}'.", filePath);
        return false;
    }

    const auto actualSha256 = QString::fromLatin1(hash.result().toHex());
    return actualSha256.compare(expectedSha256, Qt::CaseInsensitive) == 0;
}

// Every request is bounded and stops early once `stopToken` is triggered, because quitting the
// application waits for the thread that runs it.
cpr::Response GetFromApi(const std::string &path, const std::stop_token &stopToken)
{
    return cpr::Get(
        cpr::Url{std::string{Config::ApiRepository} + path},
        cpr::Header{{"Accept", "application/vnd.github.v3+json"}},
        cpr::ConnectTimeout{std::chrono::milliseconds{5s}},
        cpr::Timeout{std::chrono::milliseconds{15s}},
        cpr::ProgressCallback{[&stopToken](auto &&...) { return !stopToken.stop_requested(); }});
}

std::optional<ReleaseInfo> FetchLatestStableRelease(const std::stop_token &stopToken)
{
    const cpr::Response response = GetFromApi("/releases/latest", stopToken);

    if (response.status_code != 200) {
        LOG(Warn,
            "FetchLatestRelease: GitHub REST API response status code isn't 200. "
            "code: {} text: '{}'",
            response.status_code, response.text);
        return std::nullopt;
    }

    return Details::ParseSingleReleaseResponse(response.text);
}

std::optional<ReleaseInfo>
FetchReleaseByVersion(const QVersionNumber &version, const std::stop_token &stopToken)
{
    // Repositories differ on whether release tags carry a `v` prefix, and one repository can
    // hold both forms across its history, so try each rather than assuming a convention.
    const std::string plain = version.toString().toStdString();
    const std::array<std::string, 2> tags{"v" + plain, plain};

    for (const auto &tag : tags) {
        if (stopToken.stop_requested()) {
            return std::nullopt;
        }

        const cpr::Response response = GetFromApi("/releases/tags/" + tag, stopToken);

        if (response.status_code == 200) {
            return Details::ParseSingleReleaseResponse(response.text);
        }

        LOG(Info, "FetchReleaseByVersion: no release for tag '{}'. code: {}", tag,
            response.status_code);
    }

    LOG(Warn, "FetchReleaseByVersion: no release found for version '{}'.", plain);
    return std::nullopt;
}

std::optional<ReleaseInfo>
FetchLatestRelease(bool includePreRelease, const std::stop_token &stopToken)
{
    if (includePreRelease) {

        const cpr::Response response = GetFromApi("/releases", stopToken);

        if (response.status_code != 200) {
            LOG(Warn,
                "FetchRecentReleases: GitHub REST API response status code isn't 200. "
                "code: {} text: '{}'",
                response.status_code, response.text);
            return {};
        }
        return Details::ParseMultipleReleasesResponseFirst(response.text);
    }
    else {
        return FetchLatestStableRelease(stopToken);
    }
}

bool IsCurrentPreRelease(const std::stop_token &stopToken)
{
    const auto optInfo = Details::FetchReleaseByVersion(GetLocalVersion(), stopToken);
    if (!optInfo.has_value()) {
        LOG(Warn, "IsCurrentPreRelease: FetchReleaseByVersion() failed.");
        return false;
    }

    const auto result = optInfo->isPreRelease;

    LOG(Info, "IsCurrentPreRelease: returns {}.", result);
    return result;
}

bool NeedToUpdate(const ReleaseInfo &info)
{
    return info.version.normalized() > GetLocalVersion().normalized();
}

} // namespace Details

//////////////////////////////////////////////////

bool ReleaseInfo::CanAutoUpdate() const
{
    return !fileName.isEmpty() && !downloadUrl.empty() && fileSize != 0 && sha256.size() == 64;
}

void ReleaseInfo::OpenUrl() const
{
    QDesktopServices::openUrl(QUrl{url});
}

//////////////////////////////////////////////////

QVersionNumber GetLocalVersion()
{
    return ToVersionNumber(Config::Version::String);
}

//////////////////////////////////////////////////

void RemoveDownloadedInstallers(const QDir &tempDir)
{
    const auto entries = tempDir.entryInfoList(
        {QString{kDownloadDirPrefix} + "*"}, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto &entry : entries) {
        // An installer that still runs cannot be deleted; the next launch tries again.
        if (!QDir{entry.absoluteFilePath()}.removeRecursively()) {
            LOG(Info, "Update: Unable to remove '{}' yet.", entry.absoluteFilePath());
        }
    }
}

std::optional<ReleaseInfo> FetchUpdateRelease(std::stop_token stopToken)
{
    const auto isCurrentPreRelease = Details::IsCurrentPreRelease(stopToken);
    LOG(Info, "Update: isCurrentPreRelease: '{}'", isCurrentPreRelease);

    if (stopToken.stop_requested()) {
        return std::nullopt;
    }

    auto optInfo = Details::FetchLatestRelease(isCurrentPreRelease, stopToken);
    if (!optInfo.has_value()) {
        LOG(Warn, "Update: FetchLatestRelease() returned nullopt.");
        return std::nullopt;
    }

    const auto &latestInfo = optInfo.value();
    const auto needToUpdate = Details::NeedToUpdate(latestInfo);

    LOG(Info, "Update: Latest version: '{}'", latestInfo.version.toString());
    if (!needToUpdate) {
        LOG(Info, "Update: No need to update.");
        return std::nullopt;
    }

    LOG(Info, "Update: Need to update.");

    if (latestInfo.version.toString() == Core::Settings::GetCurrent().skipped_version) {
        LOG(Info, "Update: User skipped this new version. Ignore.");
        return std::nullopt;
    }

    if (Details::IsPortableInstallation(QDir{QCoreApplication::applicationDirPath()})) {
        // The installer would add a second copy beside the portable one, so without a file to
        // install the update window opens the release page instead.
        LOG(Info, "Update: Portable copy, leave the download to the user.");
        optInfo->fileName.clear();
        optInfo->downloadUrl.clear();
    }
    return optInfo;
}

//////////////////////////////////////////////////

bool DownloadInstall(const ReleaseInfo &info, const FnProgress &progressCallback)
{
    APD_ASSERT(Details::NeedToUpdate(info));

    if (!info.CanAutoUpdate()) {
        LOG(Warn, "DownloadInstall: Cannot auto update.");
        return false;
    }

    QTemporaryDir tempPath{QDir::temp().filePath(QString{kDownloadDirPrefix} + "XXXXXX")};
    if (!tempPath.isValid()) {
        auto errorString = tempPath.errorString();
        LOG(Warn, "DownloadInstall: QTemporaryDir construct failed. error: '{}'", errorString);
        return false;
    }

    const QString filePath = QFileInfo{tempPath.filePath(info.fileName)}.absoluteFilePath();

    LOG(Info, "DownloadInstall: Ready to download to '{}'.", filePath);

    // Begin download

    auto outFile = Details::OpenFileForDownload(filePath);
    if (!outFile.is_open()) {
        LOG(Warn, "DownloadInstall: Unable to create '{}'.", filePath);
        return false;
    }

    auto response = cpr::Download(
        outFile, cpr::Url{info.downloadUrl}, cpr::ConnectTimeout{std::chrono::milliseconds{15s}},
        // Give up on a stalled transfer, but not on a slow one: under 1 KiB/s for 30 seconds.
        cpr::LowSpeed{1024, 30},
        cpr::ProgressCallback{[&](cpr::cpr_off_t downloadTotal, cpr::cpr_off_t downloadNow,
                                  cpr::cpr_off_t uploadTotal, cpr::cpr_off_t uploadNow,
                                  intptr_t userdata) {
            LOG(Trace, "Downloaded {} / {} bytes.", downloadNow, downloadTotal);
            return progressCallback(downloadNow, downloadTotal);
        }});

    if (response.status_code != 200) {
        LOG(Warn,
            "DownloadInstall: Download response status code is not 200. code: {}, message: '{}'",
            response.status_code, response.error.message);
        return false;
    }

    if (response.downloaded_bytes != info.fileSize) {
        LOG(Warn, "Download: Download file size mismatch. Downloaded: {}, expect: {}",
            response.downloaded_bytes, info.fileSize);
        return false;
    }

    outFile.close();
    if (outFile.fail()) {
        LOG(Warn, "DownloadInstall: Unable to write '{}'.", filePath);
        return false;
    }

    if (!Details::VerifyFileSha256(filePath, info.sha256)) {
        LOG(Warn, "DownloadInstall: Downloaded file SHA-256 mismatch.");
        return false;
    }

    // Download succeeded
    //
    LOG(Info, "Download: Downloaded succeeded. filePath: '{}', size: {}", filePath,
        response.downloaded_bytes);

    if (!QProcess::startDetached(filePath)) {
        LOG(Warn, "DownloadInstall: Start installer failed.");
        return false;
    }

    // The installer runs from this directory. `RemoveDownloadedInstallers` cleans it up later.
    tempPath.setAutoRemove(false);

    return true;
}

//////////////////////////////////////////////////

AsyncChecker::AsyncChecker(FnCallback callback) : _callback{std::move(callback)} {}

AsyncChecker::~AsyncChecker()
{
    Stop();
}

void AsyncChecker::Start()
{
    _stopSource = {};
    // clang-format off
    _timer.Start(kInterval, [this] { Checker(); }, true);
    // clang-format on
}

void AsyncChecker::Stop()
{
    _stopSource.request_stop();
    _timer.Stop();
}

void AsyncChecker::Checker()
{
    LOG(Info, "Checking update...");

    do {
        const auto optReleaseInfo = Core::Update::FetchUpdateRelease(_stopSource.get_token());
        if (!optReleaseInfo.has_value()) {
            break;
        }

        _callback(optReleaseInfo.value(), !_isFirst);
    } while (false);

    _isFirst = false;
}

} // namespace Core::Update
