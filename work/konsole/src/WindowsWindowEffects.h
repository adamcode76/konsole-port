/*
    SPDX-FileCopyrightText: 2026 Konsole Windows port contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QObject>
#include <memory>

class QWidget;
class QTimer;

namespace Konsole
{
class WindowsWindowEffects final : public QObject
{
public:
    explicit WindowsWindowEffects(QWidget *window);
    ~WindowsWindowEffects() override;
    void setBlur(bool blur);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void apply();
    void refresh();
    void revealFirstFrame();
    struct Backdrop;
    std::unique_ptr<Backdrop> _backdrop;
    QTimer *_timer;

    QWidget *const _window;
    bool _blur = false;
    bool _firstShow = true;
    bool _awaitingPaint = false;
    quintptr _cloakedWindow = 0;
};
}
