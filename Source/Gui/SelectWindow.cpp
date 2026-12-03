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

#include "SelectWindow.h"

#include <QButtonGroup>
#include <QDesktopServices>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QUrl>
#include <QVBoxLayout>

#include "SettingsUi.h"
#include "Theme.h"

namespace Gui {

using namespace SettingsUi;

SelectWindow::SelectWindow(const QStringList &devices, QWidget *parent)
    : QDialog{parent}, _devices{devices}
{
    setObjectName("SelectWindow");
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowCloseButtonHint);
    setFixedWidth(400);

    auto *root = new QVBoxLayout{this};
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    _titleBar = new TitleBar{this};
    _titleBar->SetMinimizeVisible(false);
    _titleBar->SetIconVisible(false);
    root->addWidget(_titleBar);
    _frame = std::make_unique<FramelessFrame>(this, _titleBar, false);

    auto *body = new QWidget{this};
    auto *layout = new QVBoxLayout{body};
    layout->setContentsMargins(24, 8, 24, 24);
    layout->setSpacing(4);
    root->addWidget(body);

    _title = MakeLabel("pickerTitle", body, "pickerTitle");
    _title->setWordWrap(true);
    layout->addWidget(_title);
    _hint = MakeLabel("rowHint", body, "pickerHint");
    _hint->setWordWrap(true);
    layout->addWidget(_hint);
    layout->addSpacing(12);

    _group = new QButtonGroup{this};
    _group->setExclusive(true);
    if (!_devices.isEmpty()) {
        auto *card = MakeCard(body);
        for (int i = 0; i < _devices.size(); ++i) {
            if (i > 0) {
                card->layout()->addWidget(MakeDivider(card));
            }
            auto *row = new CheckRow{Icons::kEarbuds, card};
            row->setObjectName(QString{"device%1"}.arg(i));
            row->setText(_devices[i]);
            row->setCheckable(true);
            row->SetEdge(static_cast<RowEdge>(
                (i == 0 ? static_cast<int>(RowEdge::Top) : 0) |
                (i + 1 == _devices.size() ? static_cast<int>(RowEdge::Bottom) : 0)));
            _group->addButton(row, i);
            card->layout()->addWidget(row);
            _rows.push_back(row);
        }
        _rows.front()->setChecked(true);
        layout->addWidget(card);
        connect(_group, &QButtonGroup::idToggled, this, [this] {
            _use->setEnabled(_group->checkedId() >= 0);
        });
    }
    layout->addSpacing(20);

    auto *actions = new QHBoxLayout;
    actions->setSpacing(8);
    actions->addStretch(1);
    _cancel = new Button{body};
    _cancel->setObjectName("pickerCancel");
    _cancel->SetKind(Button::Kind::Standard);
    _use = new Button{body};
    _use->setObjectName("pickerUse");
    _use->SetKind(Button::Kind::Accent);
    _openSettings = new Button{body};
    _openSettings->setObjectName("pickerOpenBluetooth");
    _openSettings->SetKind(Button::Kind::Accent);
    actions->addWidget(_cancel);
    actions->addWidget(_use);
    actions->addWidget(_openSettings);
    layout->addLayout(actions);

    const bool none = _devices.isEmpty();
    _use->setVisible(!none);
    _openSettings->setVisible(none);
    _use->setDefault(!none);

    connect(_titleBar, &TitleBar::CloseClicked, this, &QDialog::reject);
    connect(_cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(_use, &QPushButton::clicked, this, &QDialog::accept);
    connect(_openSettings, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl{QStringLiteral("ms-settings:bluetooth")});
        reject();
    });
    connect(&Theme::Manager::Instance(), &Theme::Manager::Changed, this, &SelectWindow::ApplyTheme);

    Retranslate();
    ApplyTheme();
}

SelectWindow::~SelectWindow() = default;

int SelectWindow::SelectedIndex() const
{
    return result() == QDialog::Accepted ? _group->checkedId() : -1;
}

void SelectWindow::Retranslate()
{
    setWindowTitle(tr("Choose your AirPods"));
    _titleBar->SetTexts(QStringLiteral("AirPodsDesktop"), {}, {}, tr("Close"));
    _title->setText(
        _devices.isEmpty() ? tr("No AirPods are paired with this PC") : tr("Choose your AirPods"));
    _hint->setText(
        _devices.isEmpty()
            ? tr("Pair them in Windows' Bluetooth settings first: open the case near this PC, "
                 "hold the button on the back, then add them as a Bluetooth device.")
            : tr("AirPodsDesktop shows the battery and settings of the pair you choose."));
    _cancel->setText(tr("Cancel"));
    _use->setText(tr("Use these AirPods"));
    _openSettings->setText(tr("Open Bluetooth settings"));
}

void SelectWindow::ApplyTheme()
{
    const auto f = Fluent::Current();
    QString sheet =
        StyleSheet(f) +
        QStringLiteral(
            R"(QLabel[cssClass="pickerTitle"] { font-size: 20px; font-weight: 600; color: @text; })");
    sheet.replace(QStringLiteral("@text"), f.text.name(QColor::HexRgb));
    setStyleSheet(sheet);
    _frame->SetBorderColor(f.windowBorder);
    update();
}

void SelectWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange) {
        Retranslate();
    }
    QDialog::changeEvent(event);
}

void SelectWindow::showEvent(QShowEvent *event)
{
    _frame->TakeOver();
    QDialog::showEvent(event);
}

void SelectWindow::paintEvent(QPaintEvent *)
{
    QPainter painter{this};
    painter.fillRect(rect(), Fluent::Current().window);
}

bool SelectWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
    return _frame->NativeEvent(eventType, message, result) ||
           QDialog::nativeEvent(eventType, message, result);
}

} // namespace Gui
