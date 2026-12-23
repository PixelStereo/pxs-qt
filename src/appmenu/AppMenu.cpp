#include <pxs/AppMenu.h>

#include <pxs/UpdateChecker.h>

#include <QAction>
#include <QFileInfo>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
#include <QSettings>
#include <QTimer>
#include <QWidget>

namespace pxs {

namespace {
constexpr auto kRecentKey = "recentFiles";
constexpr int kRecentMax = 10;
}

AppMenu::AppMenu(const AppMenuConfig &config, QMenuBar *bar, QWidget *window)
    : QObject(bar), m_config(config), m_window(window ? window : bar->window()),
      m_updates(new UpdateChecker(config.repo, config.version, this))
{
    // The application menu. On macOS the roles move these into the system's application menu (and this menu, left empty, is not shown).
    m_app = bar->addMenu(config.name);
    auto *settings = m_app->addAction(tr("Settings…"), this, &AppMenu::settingsRequested);
    settings->setMenuRole(QAction::PreferencesRole);
    settings->setShortcut(QKeySequence::Preferences);
    auto *check = m_app->addAction(tr("Check for Updates…"), this, [this] { m_updates->check(m_window, true); });
    check->setMenuRole(QAction::ApplicationSpecificRole);
    auto *automatic = m_app->addAction(tr("Check for updates automatically"));
    automatic->setMenuRole(QAction::ApplicationSpecificRole);
    automatic->setCheckable(true);
    automatic->setChecked(m_updates->automatic());
    connect(automatic, &QAction::toggled, m_updates, &UpdateChecker::setAutomatic);

    m_file = bar->addMenu(tr("File"));
    m_file->addAction(tr("New"), QKeySequence::New, this, &AppMenu::newRequested);
    m_file->addAction(tr("Open…"), QKeySequence::Open, this, &AppMenu::openRequested);
    m_recent = m_file->addMenu(tr("Open Recent"));
    m_recent->setToolTipsVisible(true); // the whole path: two files may have the same name
    m_close = m_file->addAction(tr("Close"), QKeySequence::Close, this, &AppMenu::closeRequested);
    m_save = m_file->addAction(tr("Save"), QKeySequence::Save, this, &AppMenu::saveRequested);
    m_saveAs = m_file->addAction(tr("Save As…"), QKeySequence::SaveAs, this, &AppMenu::saveAsRequested);
    rebuildRecent();

    // A moment after the window is up, not during its construction.
    QTimer::singleShot(3000, this, [this] { m_updates->checkInBackground(m_window); });
}

QStringList AppMenu::recentFiles() const
{
    QSettings s;
    s.beginGroup(m_config.name);
    return s.value(kRecentKey).toStringList();
}

void AppMenu::addRecentFile(const QString &path)
{
    const QString clean = QFileInfo(path).absoluteFilePath();
    QStringList list = recentFiles();
    list.removeAll(clean);
    list.prepend(clean);
    while (list.size() > kRecentMax) list.removeLast();
    QSettings s;
    s.beginGroup(m_config.name);
    s.setValue(kRecentKey, list);
    rebuildRecent();
}

void AppMenu::clearRecentFiles()
{
    QSettings s;
    s.beginGroup(m_config.name);
    s.remove(kRecentKey);
    rebuildRecent();
}

void AppMenu::setDocumentOpen(bool open)
{
    m_close->setEnabled(open);
    m_save->setEnabled(open);
    m_saveAs->setEnabled(open);
}

void AppMenu::rebuildRecent()
{
    m_recent->clear();
    const QStringList list = recentFiles();
    for (const QString &path : list) {
        m_recent
            ->addAction(QFileInfo(path).fileName().replace(QLatin1Char('&'), QLatin1String("&&")), this,
                        [this, path] { emit openRecentRequested(path); })
            ->setToolTip(path);
    }
    m_recent->setEnabled(!list.isEmpty());
    if (!list.isEmpty()) {
        m_recent->addSeparator();
        m_recent->addAction(tr("Clear Menu"), this, &AppMenu::clearRecentFiles);
    }
}

} // namespace pxs
