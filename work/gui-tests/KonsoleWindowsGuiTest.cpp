/*
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "Application.h"
#include "MainWindow.h"
#include "ViewManager.h"
#include "WindowsAppearance.h"
#include "profile/ProfileManager.h"
#include "session/Session.h"
#include "session/SessionController.h"
#include "settings/ConfigurationDialog.h"
#include "terminalDisplay/TerminalColor.h"
#include "terminalDisplay/TerminalFonts.h"
#include "terminalDisplay/TerminalScrollBar.h"
#include "widgets/EditProfileDialog.h"
#include "widgets/IncrementalSearchBar.h"
#include "widgets/ViewContainer.h"

#include <KAboutData>
#include <KActionCollection>
#include <KIconTheme>
#include <KLocalizedString>
#include <KPageWidgetItem>
#include <KPageWidgetModel>
#include <KStyleManager>
#include <KXMLGUIFactory>

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontInfo>
#include <QImage>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QStandardPaths>
#include <QStyle>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QToolBar>

#include <qt_windows.h>

#include <cstring>
#include <memory>

using namespace Konsole;
using namespace Qt::StringLiterals;

namespace
{
// The same executable doubles as a deterministic native console program.
// There is no shell interpolation, filesystem access or network I/O in this mode.
int childMain()
{
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD inputMode = 0;
    DWORD outputMode = 0;
    if (!GetConsoleMode(in, &inputMode) || !GetConsoleMode(out, &outputMode)
        || !SetConsoleMode(out, outputMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)
        || !SetConsoleMode(in, (inputMode | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT) & ~ENABLE_ECHO_INPUT)) {
        return 21;
    }
    auto write = [out](const QString &str) {
        DWORD count = 0;
        return WriteConsoleW(out, str.utf16(), DWORD(str.size()), &count, nullptr) && count == DWORD(str.size());
    };
    if (!write(u"\x1b[0mKonsole GUI probe ready\r\n"_s)) {
        return 22;
    }
    for (;;) {
        wchar_t buffer[256] = {};
        DWORD count = 0;
        if (!ReadConsoleW(in, buffer, DWORD(std::size(buffer)), &count, nullptr) || count == 0) {
            return 23;
        }
        const QString command = QString::fromWCharArray(buffer, count).trimmed();
        QString reply;
        if (command == u"exit") {
            return 0;
        } else if (command == u"rows") {
            for (int i = 0; i < 320; ++i) {
                reply += u"HistoryRow%1\r\n"_s.arg(i, 3, 10, QLatin1Char('0'));
            }
            reply += u"RowsComplete\r\n"_s;
        } else if (command == u"alternate") {
            reply = u"\x1b[?1049h\x1b[2J\x1b[HAlternateScreen\r\n"_s;
        } else if (command == u"primary") {
            reply = u"\x1b[?1049lPrimaryRestored\r\n"_s;
        } else if (command == u"dim") {
            CONSOLE_SCREEN_BUFFER_INFO info{};
            if (!GetConsoleScreenBufferInfo(out, &info)) {
                return 24;
            }
            const int cols = info.srWindow.Right - info.srWindow.Left + 1;
            const int rows = info.srWindow.Bottom - info.srWindow.Top + 1;
            reply = u"Size%1x%2\r\n"_s.arg(cols).arg(rows);
        } else if (command == u"sample") {
            reply = u"0123456789 ABCDEFGHIJKLMNOPQRSTUVWXYZ\r\n"
                    "Wide text: \u65e5\u672c\u8a9e  Latin: caf\u00e9  Greek: \u03a9\r\n"
                    "\x1b[38;2;252;252;252m\u2588\u2588\u2588\u2588\u2588\u2588\u2588\u2588\x1b[0m\r\n"
                    "SampleComplete\r\n"_s;
        } else {
            reply = u"ChildReceived-%1\r\n"_s.arg(command);
        }
        if (!write(reply)) {
            return 25;
        }
    }
}

QString visibleText(TerminalDisplay *display)
{
    if (!display || !display->screenWindow()) {
        return {};
    }
    auto window = display->screenWindow();
    const Character *image = window->getImage();
    if (!image) {
        return {};
    }
    QString text;
    for (int row = 0; row < window->windowLines(); ++row) {
        for (int col = 0; col < window->windowColumns(); ++col) {
            const auto &cell = image[row * window->windowColumns() + col];
            // Skip continuation cells of wide characters. The probe uses no combining sequences.
            if (cell.character && !cell.rendition.f.extended) {
                text.append(QChar::fromUcs4(cell.character));
            }
        }
        text.append(QLatin1Char('\n'));
    }
    return text;
}

template<typename T>
T *visibleDialog()
{
    for (auto *widget : QApplication::topLevelWidgets()) {
        if (auto *dialog = qobject_cast<T *>(widget); dialog && dialog->isVisible()) {
            return dialog;
        }
    }
    return nullptr;
}

void sendLine(TerminalDisplay *display, const QString &command)
{
    QTest::keyClicks(display, command);
    QTest::keyClick(display, Qt::Key_Return);
}

bool containsShortcut(QAction *action, const QKeySequence &key)
{
    return action && action->shortcuts().contains(key);
}

bool saveWidget(QWidget *widget, const QString &name)
{
    const auto path = qEnvironmentVariable("KONSOLE_GUI_TEST_OUTPUT");
    return path.isEmpty() || (QDir().mkpath(path) && widget->grab().save(QDir(path).filePath(name)));
}
}

class KonsoleWindowsGuiTest final : public QObject
{
    Q_OBJECT

    std::unique_ptr<Application> m_application;
    Profile::Ptr m_profile;
    QString m_originalCommand;
    QStringList m_originalArguments;
    QTemporaryDir m_directory{QDir::currentPath() + u"/gui-probe-XXXXXX"_s};
    QPointer<MainWindow> m_window;
    QPointer<TerminalDisplay> m_display;
    QPointer<Session> m_session;

    ViewManager *manager() const
    {
        return m_window->viewManager();
    }

    QAction *windowAction(const QString &name) const
    {
        return m_window->actionCollection()->action(name);
    }

    QAction *sessionAction(const QString &name) const
    {
        const auto *controller = manager()->activeViewController();
        return controller ? controller->actionCollection()->action(name) : nullptr;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_directory.isValid());
        const auto testData = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        QCOMPARE(QDir(testData).absolutePath(), QDir(qEnvironmentVariable("KONSOLE_PORTABLE_ROOT")).absolutePath());
        qInfo() << "Platform" << QApplication::platformName() << "DPI scale" << qApp->devicePixelRatio();
        qInfo() << "Style" << qApp->style()->name() << "font" << qApp->font().family()
                << "scheme" << QFileInfo(qApp->property("KDE_COLOR_SCHEME_PATH").toString()).fileName();

        auto parser = QSharedPointer<QCommandLineParser>::create();
        Application::populateCommandLineParser(parser.get());
        QVERIFY(parser->parse({u"konsole"_s, u"--separate"_s}));
        m_application = std::make_unique<Application>(parser, QStringList{});
        m_profile = ProfileManager::instance()->defaultProfile();
        QVERIFY(m_profile);
        m_originalCommand = m_profile->command();
        m_originalArguments = m_profile->arguments();
        // Change only this process's in-memory copy. New tabs and splits now launch
        // the probe, preserving the shipped font, color, scrolling and key settings.
        const auto exe = QCoreApplication::applicationFilePath();
        m_profile->setProperty(Profile::Command, exe);
        m_profile->setProperty(Profile::Arguments, QStringList{exe, u"--konsole-gui-probe"_s});
    }

    void init()
    {
        m_window = m_application->newMainWindow();
        m_window->setAttribute(Qt::WA_DeleteOnClose, false);
        m_session = m_window->createSession(m_profile, m_directory.path());
        QVERIFY(m_session);
        m_window->show();
        QTRY_VERIFY_WITH_TIMEOUT(manager()->activeViewController() != nullptr, 5000);
        m_display = manager()->activeViewController()->view();
        QVERIFY(m_display);
        QTRY_VERIFY_WITH_TIMEOUT(m_session && m_session->isRunning(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(visibleText(m_display).contains(u"Konsole GUI probe ready"), 5000);
        m_display->setFocus();
        QCOMPARE(manager()->sessionCount(), 1);
    }

    void cleanup()
    {
        for (QWidget *top : QApplication::topLevelWidgets()) {
            if (auto *dialog = qobject_cast<QDialog *>(top); dialog && dialog->isVisible()) {
                dialog->reject();
            }
        }
        if (m_window) {
            const auto sessions = manager()->sessions();
            for (auto *session : sessions) {
                if (session) {
                    session->close();
                }
            }
            // ViewManager emits empty() before removing the final mapping.
            // MainWindow closes in response. This harness owns the widget
            // and has explicitly disabled delete-on-close.
            QTRY_VERIFY_WITH_TIMEOUT(!m_window || !m_window->isVisible() || manager()->sessions().isEmpty(), 5000);
            delete m_window.data();
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        m_session.clear();
        m_display.clear();
    }

    void cleanupTestCase()
    {
        if (m_profile) {
            m_profile->setProperty(Profile::Command, m_originalCommand);
            m_profile->setProperty(Profile::Arguments, m_originalArguments);
        }
        m_application.reset();
    }

    void defaultAppearance()
    {
        const auto *style = qApp->style();
        QVERIFY2(style->name().contains(u"breeze", Qt::CaseInsensitive), qPrintable(style->name()));
        QCOMPARE(QFontInfo(qApp->font()).family(), u"Noto Sans"_s);
        qInfo() << "Application font" << qApp->font() << QFontInfo(qApp->font()).styleName()
                << QFontInfo(qApp->font()).weight() << "Toolbar" << m_window->findChild<QToolBar *>()->font();
        QCOMPARE(qApp->font().pointSize(), 10);
        QVERIFY(QFontDatabase::hasFamily(u"Hack"_s));
        const auto font = m_display->terminalFont()->getVTFont();
        QCOMPARE(QFontInfo(font).family(), u"Hack"_s);
        QCOMPARE(font.pointSize(), 13);
        QCOMPARE(m_display->terminalFont()->lineSpacing(), 0u);
        QCOMPARE(m_profile->property<int>(Profile::TerminalMargin), 1);
        QCOMPARE(m_profile->property<int>(Profile::TerminalColumns), 110);
        QCOMPARE(m_profile->property<int>(Profile::TerminalRows), 28);
        QVERIFY(m_display->terminalFont()->fontWidth() > 0);
        QVERIFY(m_display->terminalFont()->fontHeight() > 0);
        QCOMPARE(m_display->terminalColor()->backgroundColor().rgb(), qRgb(25, 24, 46));
        QCOMPARE(m_display->terminalColor()->foregroundColor().rgb(), qRgb(226, 226, 250));
        for (auto *bar : m_window->findChildren<QToolBar *>(QString(), Qt::FindDirectChildrenOnly)) {
            QVERIFY(!bar->isVisible());
        }
        QCOMPARE(qApp->palette().color(QPalette::Active, QPalette::Window).rgb(), qRgb(32, 35, 38));
        QCOMPARE(qApp->palette().color(QPalette::Active, QPalette::Highlight).rgb(), qRgb(61, 174, 233));
        for (const auto &name : {u"utilities-terminal"_s, u"tab-new"_s, u"edit-copy"_s, u"edit-paste"_s, u"edit-find"_s,
                                 u"view-split-left-right"_s, u"view-split-top-bottom"_s}) {
            QVERIFY2(!QIcon::fromTheme(name).pixmap(22, 22).isNull(), qPrintable(name));
        }
        QVERIFY(saveWidget(m_window, u"01-default.png"_s));
    }

    void xmlGuiMenusAndShortcuts()
    {
        const auto menus = {u"file"_s, u"edit"_s, u"view"_s, u"settings"_s, u"plugins"_s, u"help"_s};
        for (const auto &name : menus) {
            auto *menu = qobject_cast<QMenu *>(m_window->guiFactory()->container(name, m_window));
            QVERIFY2(menu != nullptr, qPrintable(name));
            QVERIFY2(!menu->actions().isEmpty(), qPrintable(name));
            QVERIFY2(m_window->menuBar()->actions().contains(menu->menuAction()), qPrintable(name));
        }
        auto *plugins = qobject_cast<QMenu *>(m_window->guiFactory()->container(u"plugins"_s, m_window));
        int enabledPlugins = 0;
        for (auto *action : plugins->actions()) {
            if (action->isEnabled() && !action->isSeparator()) {
                ++enabledPlugins;
            }
        }
        QVERIFY2(enabledPlugins >= 2, "Quick Commands and SSH Manager must both be present in the staged package");
        QVERIFY(windowAction(u"bookmark"_s));
        QVERIFY(windowAction(u"window-colorscheme-menu"_s));
        QVERIFY(windowAction(u"manage-profiles"_s));
        QVERIFY(m_window->findChildren<QToolBar *>().size() >= 2);
        QVERIFY(containsShortcut(windowAction(u"new-tab"_s), Qt::CTRL | Qt::SHIFT | Qt::Key_T));
        QVERIFY(containsShortcut(windowAction(u"new-window"_s), Qt::CTRL | Qt::SHIFT | Qt::Key_N));
        QVERIFY(containsShortcut(sessionAction(u"close-session"_s), Qt::CTRL | Qt::SHIFT | Qt::Key_W));
        QVERIFY(containsShortcut(sessionAction(u"edit_copy"_s), Qt::CTRL | Qt::SHIFT | Qt::Key_C));
        QVERIFY(containsShortcut(sessionAction(u"edit_paste"_s), Qt::CTRL | Qt::SHIFT | Qt::Key_V));
        QVERIFY(containsShortcut(sessionAction(u"edit_find"_s), Qt::CTRL | Qt::SHIFT | Qt::Key_F));
        QVERIFY(containsShortcut(windowAction(u"split-view-left-right"_s), Qt::CTRL | Qt::Key_ParenLeft));
        QVERIFY(containsShortcut(windowAction(u"split-view-top-bottom"_s), Qt::CTRL | Qt::Key_ParenRight));
    }

    void realInputAndReadOnly()
    {
        sendLine(m_display, u"hello42"_s);
        QTRY_VERIFY_WITH_TIMEOUT(visibleText(m_display).contains(u"ChildReceived-hello42"), 5000);
        auto *readOnly = sessionAction(u"view-readonly"_s);
        QVERIFY(readOnly && readOnly->isEnabled());
        readOnly->trigger();
        // The view is updated by a deferred Qt callback to keep the
        // message widget from resizing a tab during detachment.
        QTRY_VERIFY(m_session->isReadOnly() && m_display->getReadOnly());
        QVERIFY(!sessionAction(u"edit_paste"_s)->isEnabled());
        QTest::keyClicks(m_display, u"blocked"_s);
        readOnly->trigger();
        QTRY_VERIFY(!m_session->isReadOnly() && !m_display->getReadOnly());
        sendLine(m_display, u"after"_s);
        QTRY_VERIFY2_WITH_TIMEOUT(visibleText(m_display).contains(u"ChildReceived-after"), qPrintable(visibleText(m_display).simplified()), 5000);
        QVERIFY(!visibleText(m_display).contains(u"blocked"));
    }

    void scrollSelectFindAndClear()
    {
        sendLine(m_display, u"rows"_s);
        QTRY_VERIFY_WITH_TIMEOUT(visibleText(m_display).contains(u"RowsComplete"), 8000);
        auto screen = m_display->screenWindow();
        QVERIFY(screen);
        QVERIFY(screen->lineCount() >= 320);
        QCOMPARE(m_display->scrollBar()->scrollBarPosition(), Enum::ScrollBarRight);
        QVERIFY(screen->atEndOfOutput());
        const int bottom = screen->currentLine();
        m_display->scrollScreenWindow(ScreenWindow::ScrollLines, -8);
        QCOMPARE(screen->currentLine(), bottom - 8);
        QVERIFY(!screen->trackOutput());
        m_display->scrollScreenWindow(ScreenWindow::ScrollPages, 1);
        QVERIFY(screen->atEndOfOutput());
        QVERIFY(screen->trackOutput());
        auto *find = sessionAction(u"edit_find"_s);
        QVERIFY(find && find->isEnabled());
        find->trigger();
        auto *bar = m_display->searchBar();
        QTRY_VERIFY(bar && bar->isVisible());
        auto *edit = bar->findChild<QLineEdit *>();
        QVERIFY(edit);
        edit->clear();
        QTest::keyClicks(edit, u"HistoryRow037"_s);
        QTRY_VERIFY_WITH_TIMEOUT(screen->currentResultLine() >= 0 && visibleText(m_display).contains(u"HistoryRow037"), 5000);
        const int matchedRow = screen->currentResultLine();
        screen->setSelectionByLineRange(matchedRow, matchedRow);
        QCOMPARE(screen->selectedText(Screen::PlainText).trimmed(), u"HistoryRow037"_s);
        QTRY_VERIFY(sessionAction(u"edit_copy"_s)->isEnabled());
        QVERIFY(saveWidget(m_window, u"02-history-search.png"_s));
        screen->clearSelection();
        QTest::keyClick(edit, Qt::Key_Escape);
        QTRY_VERIFY(!bar->isVisible());
        auto *clear = sessionAction(u"clear-history"_s);
        QVERIFY(clear && clear->isEnabled());
        clear->trigger();
        QTRY_COMPARE(screen->lineCount(), screen->windowLines());
    }

    void newTabReorderAndClose()
    {
        auto *tabs = manager()->activeContainer();
        QCOMPARE(tabs->count(), 1);
        const int original = m_session->sessionId();
        QSignalSpy activated(manager(), &ViewManager::activeViewChanged);
        QTest::keyClick(m_display, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE_WITH_TIMEOUT(tabs->count(), 2, 5000);
        QVERIFY(!activated.isEmpty());
        QTRY_VERIFY(tabs->tabBar()->isVisible());
        QTRY_VERIFY(manager()->currentSession() > 0 && manager()->currentSession() != original);
        const int second = manager()->currentSession();
        auto secondDisplay = manager()->activeViewController()->view();
        QTRY_VERIFY_WITH_TIMEOUT(visibleText(secondDisplay).contains(u"Konsole GUI probe ready"), 5000);
        sendLine(secondDisplay, u"secondtab"_s);
        QTRY_VERIFY(visibleText(secondDisplay).contains(u"ChildReceived-secondtab"));
        QVERIFY(!visibleText(m_display).contains(u"secondtab"));
        tabs->moveTabLeft();
        QTRY_COMPARE(manager()->sessionList().first(), QString::number(second));
        tabs->moveTabRight();
        QTRY_COMPARE(manager()->sessionList().first(), QString::number(original));
        QTRY_COMPARE(manager()->currentSession(), second);
        QVERIFY(saveWidget(m_window, u"03-tabs.png"_s));
        QVERIFY(!manager()->activeViewController()->session()->isForegroundProcessActive());
        QTest::keyClick(secondDisplay, Qt::Key_W, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE_WITH_TIMEOUT(tabs->count(), 1, 5000);
        QTRY_COMPARE(manager()->currentSession(), original);
        QVERIFY(m_session && m_session->isRunning());
    }

    void splitLayoutAndFocus()
    {
        auto *horizontal = windowAction(u"split-view-left-right"_s);
        auto *vertical = windowAction(u"split-view-top-bottom"_s);
        QVERIFY(horizontal && horizontal->isEnabled());
        QVERIFY(vertical && vertical->isEnabled());
        horizontal->trigger();
        QTRY_COMPARE(manager()->sessionCount(), 2);
        QTRY_VERIFY(manager()->activeViewController()->session() != m_session);
        auto right = manager()->activeViewController()->view();
        QTRY_VERIFY_WITH_TIMEOUT(visibleText(right).contains(u"Konsole GUI probe ready"), 5000);
        QVERIFY(m_display->mapTo(m_window, QPoint{}).x() < right->mapTo(m_window, QPoint{}).x());
        QVERIFY(m_display->isVisible() && right->isVisible());
        vertical->trigger();
        QTRY_COMPARE(manager()->sessionCount(), 3);
        QTRY_VERIFY(manager()->activeViewController()->view() != right);
        auto bottom = manager()->activeViewController()->view();
        QTRY_VERIFY_WITH_TIMEOUT(visibleText(bottom).contains(u"Konsole GUI probe ready"), 5000);
        QVERIFY(right->mapTo(m_window, QPoint{}).y() < bottom->mapTo(m_window, QPoint{}).y());
        QCOMPARE(manager()->activeContainer()->count(), 1);
        const auto hierarchy = manager()->viewHierarchy();
        QCOMPARE(hierarchy.size(), 1);
        QVERIFY(hierarchy.first().contains(QLatin1Char('[')));
        QVERIFY(hierarchy.first().contains(QLatin1Char('{')));
        auto *equal = windowAction(u"equal-size-view"_s);
        QVERIFY(equal && equal->isEnabled());
        equal->trigger();
        QTRY_VERIFY(qAbs(right->height() - bottom->height()) <= 2);
        sendLine(bottom, u"bottom"_s);
        QTRY_VERIFY(visibleText(bottom).contains(u"ChildReceived-bottom"));
        QVERIFY(!visibleText(right).contains(u"ChildReceived-bottom"));
        const auto layoutPath = m_directory.filePath(u"split layout.json"_s);
        manager()->saveLayout(layoutPath);
        QFile layout(layoutPath);
        QVERIFY(layout.open(QIODevice::ReadOnly));
        QVERIFY(QJsonDocument::fromJson(layout.readAll()).isObject());
        QVERIFY(saveWidget(m_window, u"04-split.png"_s));
        sendLine(bottom, u"exit"_s);
        QTRY_COMPARE_WITH_TIMEOUT(manager()->sessionCount(), 2, 5000);
        QVERIFY(right && right->isVisible());
        QVERIFY(m_session && m_session->isRunning());
    }

    void resizeAndFontZoom()
    {
        const auto oldColumns = m_display->columns();
        const auto oldRows = m_display->lines();
        const auto oldSize = m_display->terminalFont()->getVTFont().pointSizeF();
        auto *zoom = sessionAction(u"enlarge-font"_s);
        auto *reset = sessionAction(u"reset-font-size"_s);
        QVERIFY(zoom && reset);
        zoom->trigger();
        QTRY_COMPARE(m_display->terminalFont()->getVTFont().pointSizeF(), oldSize + 1.0);
        reset->trigger();
        QTRY_COMPARE(m_display->terminalFont()->getVTFont().pointSizeF(), oldSize);
        m_window->resize(m_window->width() + 96, m_window->height() + 80);
        QTRY_VERIFY(m_display->columns() > oldColumns);
        QTRY_VERIFY(m_display->lines() > oldRows);
        const QString marker = u"Size%1x%2"_s.arg(m_display->columns()).arg(m_display->lines());
        // The PTY can coalesce resize notifications. Query only after Qt's
        // resize queue has drained, retrying the actual child if necessary.
        for (int attempt = 0; attempt < 5 && !visibleText(m_display).contains(marker); ++attempt) {
            sendLine(m_display, u"dim"_s);
            QTest::qWaitFor([this, &marker]() { return visibleText(m_display).contains(marker); }, 300);
        }
        QVERIFY2(visibleText(m_display).contains(marker), qPrintable(visibleText(m_display)));
    }

    void profilesAndTransparencyControls()
    {
        const auto profiles = ProfileManager::instance()->allProfiles();
        QVERIFY(profiles.size() >= 3);
        QVERIFY(!m_originalCommand.isEmpty());
        auto *manage = windowAction(u"manage-profiles"_s);
        QVERIFY(manage && manage->isEnabled());
        manage->trigger();
        QTRY_VERIFY(visibleDialog<ConfigurationDialog>());
        auto *settings = visibleDialog<ConfigurationDialog>();
        QVERIFY(settings->currentPage());
        QCOMPARE(settings->currentPage()->name(), u"Profiles"_s);
        QVERIFY(settings->findChildren<KPageWidgetItem *>().size() >= 5);
        QVERIFY(saveWidget(settings, u"05-settings.png"_s));
        settings->reject();
        QTRY_VERIFY(!visibleDialog<ConfigurationDialog>());
        auto *edit = sessionAction(u"edit-current-profile"_s);
        QVERIFY(edit && edit->isEnabled());
        edit->trigger();
        QTRY_VERIFY(visibleDialog<EditProfileDialog>());
        auto *editor = visibleDialog<EditProfileDialog>();
        auto *pages = editor->findChild<KPageWidgetModel *>();
        QVERIFY(pages);
        QCOMPARE(pages->rowCount(), 7);
        KPageWidgetItem *appearance = nullptr;
        for (int row = 0; row < pages->rowCount(); ++row) {
            auto *page = pages->item(pages->index(row, 0));
            QVERIFY(page);
            if (page->name() == u"Appearance") {
                appearance = page;
                break;
            }
        }
        QVERIFY(appearance);
        editor->setCurrentPage(appearance);
        auto *schemes = editor->findChild<QListView *>(u"colorSchemeList"_s);
        QVERIFY(schemes && schemes->model() && schemes->model()->rowCount() > 5);
        QVERIFY(saveWidget(editor, u"06-profile.png"_s));
        auto *button = editor->findChild<QPushButton *>(u"editColorSchemeButton"_s);
        QVERIFY(button && button->isEnabled());
        button->click();
        QTRY_VERIFY(editor->findChild<QSlider *>(u"transparencySlider"_s));
        auto *slider = editor->findChild<QSlider *>(u"transparencySlider"_s);
        auto *blur = editor->findChild<QCheckBox *>(u"blurCheckBox"_s);
        QVERIFY(slider->isVisible() && slider->isEnabled());
        QVERIFY(blur && blur->isVisible() && blur->isEnabled());
        slider->setValue(30);
        QCOMPARE(slider->value(), 30);
        blur->setChecked(true);
        QVERIFY(blur->isChecked());
        auto *colorDialog = qobject_cast<QDialog *>(slider->window());
        QVERIFY(colorDialog && colorDialog != editor);
        QVERIFY(saveWidget(colorDialog, u"07-color-editor.png"_s));
        colorDialog->reject();
        editor->reject();
        QTRY_VERIFY(!visibleDialog<EditProfileDialog>());
    }

    void windowsBackdropLifecycle()
    {
        const auto native = reinterpret_cast<HWND>(m_window->winId());
        auto backdrop = [native]() -> HWND {
            for (auto child = GetTopWindow(nullptr); child; child = GetWindow(child, GW_HWNDNEXT)) {
                DWORD pid = 0;
                GetWindowThreadProcessId(child, &pid);
                if (pid == GetCurrentProcessId() && GetPropW(child, L"Konsole.DirectComposition.Backdrop") == native) {
                    return child;
                }
            }
            return nullptr;
        };
        for (int i = 0; i < 3; ++i) {
            QVERIFY(QMetaObject::invokeMethod(m_window, "setBlur", Q_ARG(bool, true)));
            QTRY_VERIFY_WITH_TIMEOUT(backdrop() != nullptr, 1500);
            QTest::qWait(125);
            QVERIFY(QMetaObject::invokeMethod(m_window, "setBlur", Q_ARG(bool, false)));
            QVERIFY(!backdrop());
        }
    }

    void backgroundAlphaAndOpaqueGlyphs()
    {
        sendLine(m_display, u"sample"_s);
        QTRY_VERIFY_WITH_TIMEOUT(visibleText(m_display).contains(u"SampleComplete"), 5000);
        const auto text = visibleText(m_display);
        QVERIFY2(text.contains(u"caf\u00e9") && text.contains(u"\u03a9") && text.contains(u"\u65e5\u672c\u8a9e"), qPrintable(text));
        QCOMPARE(m_window->windowOpacity(), 1.0);
        auto *colors = m_display->terminalColor();
        const qreal originalOpacity = colors->opacity();
        for (const qreal opacity : {1.0, 0.75, 0.4}) {
            colors->setOpacity(opacity);
            QCOMPARE(qAlpha(colors->blendColor()), qRound(opacity * 255));
            QImage capture(m_display->size(), QImage::Format_ARGB32_Premultiplied);
            capture.fill(Qt::transparent);
            m_display->render(&capture, QPoint(), QRegion(), QWidget::DrawChildren);
            const QRect content = m_display->contentRect().intersected(capture.rect()).adjusted(2, 2, -2, -2);
            QVERIFY(content.isValid());
            int backgroundPixels = 0;
            int opaqueGlyphPixels = 0;
            for (int y = content.top(); y <= content.bottom(); ++y) {
                const auto *row = reinterpret_cast<const QRgb *>(capture.constScanLine(y));
                for (int x = content.left(); x <= content.right(); ++x) {
                    const QRgb pixel = row[x];
                    if (qAbs(qAlpha(pixel) - qRound(opacity * 255)) <= 1 && qRed(pixel) < 55 && qGreen(pixel) < 55 && qBlue(pixel) < 55) {
                        ++backgroundPixels;
                    }
                    if (qAlpha(pixel) == 255 && qRed(pixel) >= 245 && qGreen(pixel) >= 245 && qBlue(pixel) >= 245) {
                        ++opaqueGlyphPixels;
                    }
                }
            }
            qInfo() << "Painted opacity" << opacity << "background pixels" << backgroundPixels << "opaque light pixels" << opaqueGlyphPixels;
            QVERIFY(backgroundPixels > content.width() * content.height() / 2);
            QVERIFY(opaqueGlyphPixels >= 80);
        }
        colors->setOpacity(originalOpacity);
        QCOMPARE(m_window->windowOpacity(), 1.0);
    }
};

int main(int argc, char **argv)
{
    if (argc == 2 && std::strcmp(argv[1], "--konsole-gui-probe") == 0) {
        return childMain();
    }
    const auto root = qEnvironmentVariable("KONSOLE_PORTABLE_ROOT");
    if (root.isEmpty() || !QDir::isAbsolutePath(root)
        || QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).absolutePath() != QDir(root).absolutePath()) {
        qFatal("This test requires the isolated portable Qt runtime and a private KONSOLE_PORTABLE_ROOT.");
    }
    QCoreApplication::setApplicationName(u"konsole"_s);
    KIconTheme::initTheme();
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    KStyleManager::initStyle();
    KLocalizedString::setApplicationDomain("konsole");
    KLocalizedString::setLanguages({u"en_US"_s});
    KAboutData about(u"konsole"_s, u"Konsole"_s, u"GUI tests"_s);
    KAboutData::setApplicationData(about);
    WindowsAppearance::initialize(app);
    app.setWindowIcon(QIcon::fromTheme(u"utilities-terminal"_s));
    KonsoleWindowsGuiTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "KonsoleWindowsGuiTest.moc"

