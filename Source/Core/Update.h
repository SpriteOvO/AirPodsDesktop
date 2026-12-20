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

#pragma once

#include <fstream>
#include <string>
#include <optional>
#include <stop_token>

#include <QDir>
#include <QString>
#include <QVersionNumber>

#include "../Helper.h"

namespace Core::Update {

using namespace std::chrono_literals;

using FnProgress = std::function<bool(size_t downloaded, size_t total)>;

struct ReleaseInfo {
    bool CanAutoUpdate() const;
    void OpenUrl() const;

    QVersionNumber version;
    QString url;
    QString fileName;
    std::string downloadUrl;
    size_t fileSize{0};
    QString sha256;
    QString changeLog;
    bool isPreRelease{false};
};

namespace Details {

std::optional<ReleaseInfo> ParseSingleReleaseResponse(const std::string &text);
std::optional<ReleaseInfo> ParseMultipleReleasesResponseFirst(const std::string &text);
bool IsCompatibleInstallerAsset(const QString &fileName, const QString &systemName);
bool IsPortableInstallation(const QDir &applicationDir);
std::ofstream OpenFileForDownload(const QString &filePath);
bool VerifyFileSha256(const QString &filePath, const QString &expectedSha256);

} // namespace Details

QVersionNumber ToVersionNumber(QString str);

QVersionNumber GetLocalVersion();

// Removes the installers that earlier updates left in the temporary directory.
void RemoveDownloadedInstallers(const QDir &tempDir = QDir::temp());

std::optional<ReleaseInfo> FetchUpdateRelease(std::stop_token stopToken = {});
bool DownloadInstall(const ReleaseInfo &info, const FnProgress &progressCallback);

class AsyncChecker
{
public:
    using FnCallback =
        std::function<void(const Core::Update::ReleaseInfo &releaseInfo, bool silent)>;

    AsyncChecker(FnCallback callback);
    ~AsyncChecker();

    void Start();
    void Stop();

private:
    constexpr static auto kInterval = 1h;

    FnCallback _callback;
    // Declared before the timer, whose thread reads it.
    std::stop_source _stopSource;
    Helper::Timer _timer;
    bool _isFirst = true;

    void Checker();
};

} // namespace Core::Update
