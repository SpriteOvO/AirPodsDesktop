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

#include <memory>
#include <vector>

#include <QDialog>
#include <QStringList>

class QButtonGroup;
class QLabel;
class QVBoxLayout;

namespace Gui {

namespace SettingsUi {
class TitleBar;
class FramelessFrame;
class Button;
class CheckRow;
} // namespace SettingsUi

//
// "Choose your AirPods": the paired AirPods as rows, one to pick, drawn like the settings
// window. With none paired it says so and opens Windows' Bluetooth settings instead of a
// message box (critique F6).
//
class SelectWindow : public QDialog
{
    Q_OBJECT

public:
    explicit SelectWindow(const QStringList &devices, QWidget *parent = nullptr);
    ~SelectWindow() override;

    // The picked row once the dialog was accepted; -1 otherwise.
    int SelectedIndex() const;

protected:
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void changeEvent(QEvent *event) override;

private:
    void ApplyTheme();
    void Retranslate();

    QStringList _devices;
    SettingsUi::TitleBar *_titleBar{nullptr};
    std::unique_ptr<SettingsUi::FramelessFrame> _frame;
    QLabel *_title{nullptr}, *_hint{nullptr};
    QButtonGroup *_group{nullptr};
    std::vector<SettingsUi::CheckRow *> _rows;
    SettingsUi::Button *_use{nullptr}, *_cancel{nullptr}, *_openSettings{nullptr};
};

} // namespace Gui
