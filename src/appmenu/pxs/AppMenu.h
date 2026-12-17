#pragma once

// The first two menus of every Pixel Stereo application, the same everywhere:
//
//     <App name>                 (on macOS: the application menu)
//         Settings…
//         Check for Updates…
//         Check for updates automatically   (a check box)
//     File
//         New · Open… · Open Recent ▸ · Close · Save · Save As…
//
// The application says what each one does by connecting the signals; the menu knows nothing of its documents. The releases are the
// application's GitHub Releases (UpdateChecker). Create it before the application's own menus so that these come first.
//
//     auto *menu = new pxs::AppMenu({"Krumb", "PixelStereo/Krumb", QApplication::applicationVersion()}, window->menuBar());
//     connect(menu, &pxs::AppMenu::openRequested, this, &MainWindow::open);
//     menu->fileMenu()->addAction(...);   // what only this application has goes below the standard entries

#include <QObject>
#include <QString>
#include <QStringList>

class QAction;
class QMenu;
class QMenuBar;
class QWidget;

namespace pxs {

class UpdateChecker;

struct AppMenuConfig {
    QString name;    // the title of the first menu, and what the dialogs call the application
    QString repo;    // "owner/name" on GitHub: its latest release is the latest version
    QString version; // the running version, "1.2.3" (a leading v is ignored)
};

class AppMenu : public QObject {
    Q_OBJECT
public:
    // `window` is where the update dialogs are anchored. The menus are added to `bar`.
    AppMenu(const AppMenuConfig &config, QMenuBar *bar, QWidget *window = nullptr);

    QMenu *appMenu() const { return m_app; }
    QMenu *fileMenu() const { return m_file; }
    UpdateChecker *updates() const { return m_updates; }

    // The documents last opened or saved, the most recent first, kept between runs per application.
    QStringList recentFiles() const;
    void addRecentFile(const QString &path);
    void clearRecentFiles();

    // Save and Save As only mean something while a document is open; Close likewise.
    void setDocumentOpen(bool open);

signals:
    void settingsRequested();
    void newRequested();
    void openRequested();
    void openRecentRequested(const QString &path);
    void closeRequested();
    void saveRequested();
    void saveAsRequested();

private:
    void rebuildRecent();

    AppMenuConfig m_config;
    QWidget *m_window;
    QMenu *m_app = nullptr;
    QMenu *m_file = nullptr;
    QMenu *m_recent = nullptr;
    QAction *m_close = nullptr;
    QAction *m_save = nullptr;
    QAction *m_saveAs = nullptr;
    UpdateChecker *m_updates = nullptr;
};

} // namespace pxs
