// The application menu and File menu every application has, and the comparison of versions of the update check
#include <pxs/AppMenu.h>
#include <pxs/UpdateChecker.h>
#include <pxs/UpdateInstaller.h>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QTemporaryDir>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QSettings>
#include <QSignalSpy>
#include <QTcpServer>
#include <cstdio>

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

static QStringList titles(const QMenu *menu)
{
    QStringList out;
    for (const QAction *a : menu->actions()) if (!a->isSeparator()) out << a->text();
    return out;
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("pxs-appmenu-test");
    QCoreApplication::setApplicationName("pxs-appmenu-test");
    QSettings().clear();

    using pxs::UpdateChecker;
    CHECK(UpdateChecker::isNewer("v1.10.0", "1.9.2"));
    CHECK(UpdateChecker::isNewer("1.0.1", "1.0"));
    CHECK(!UpdateChecker::isNewer("1.0.0", "1.0"));
    CHECK(!UpdateChecker::isNewer("v1.2.3", "1.2.3"));
    CHECK(!UpdateChecker::isNewer("0.9.9", "1.0.0"));
    CHECK(UpdateChecker::isNewer("1.0.0", "1.0.0-beta"));
    CHECK(!UpdateChecker::isNewer("1.0.0-beta", "1.0.0"));
    CHECK(!UpdateChecker::isNewer("v0.3.2", "0.3.2+1+")); // a local build
    CHECK(UpdateChecker::isNewer("v0.3.3", "0.3.2+1+"));

    // The files of a release (what GitHub lists) and the one that replaces this application on each system
    QJsonArray assets;
    for (const char *name : {"Krumb-linux-arm64-v1.0.0.AppImage", "Krumb-linux-x64-v1.0.0.AppImage", "Krumb-linux-x64-v1.0.0.tar.gz",
                             "Krumb-macos-arm64-v1.0.0.zip", "Krumb-macos-x64-v1.0.0.zip", "Krumb-windows-x64-v1.0.0-Setup.exe"})
        assets.append(QJsonObject{{"name", name}, {"browser_download_url", QString("https://example.org/") + name},
                                  {"digest", "sha256:" + QString(64, 'A')}});
    using pxs::UpdateInstaller;
    CHECK(UpdateInstaller::pick(assets, "macos", "arm64", false).name == "Krumb-macos-arm64-v1.0.0.zip");
    CHECK(UpdateInstaller::pick(assets, "macos", "x64", false).name == "Krumb-macos-x64-v1.0.0.zip");
    CHECK(UpdateInstaller::pick(assets, "linux", "x64", true).name == "Krumb-linux-x64-v1.0.0.AppImage");
    CHECK(!UpdateInstaller::pick(assets, "linux", "x64", false).valid()); // a tarball cannot replace itself
    CHECK(UpdateInstaller::pick(assets, "windows", "x64", false).name == "Krumb-windows-x64-v1.0.0-Setup.exe");
    CHECK(!UpdateInstaller::pick(assets, "windows", "arm64", false).valid());
    CHECK(UpdateInstaller::pick(assets, "macos", "arm64", false).sha256 == QString(64, 'a'));

    // Windows: over the installation that runs, once it has quit
    const QStringList mine{"", R"(C:\Users\a b\AppData\Local\Programs\Krumb)"};
    CHECK(UpdateInstaller::installedForThisUser(mine, "c:/users/A b/AppData/Local/Programs/Krumb/app"));
    CHECK(!UpdateInstaller::installedForThisUser(mine, "C:/Program Files/Krumb/app"));
    CHECK(!UpdateInstaller::installedForThisUser({""}, "/app"));
    CHECK(UpdateInstaller::installerArguments(true, 42, "K 1.exe") == R"(/S /CurrentUser /PID=42 /RESTART="K 1.exe")");
    CHECK(UpdateInstaller::installerArguments(false, 42, "K.exe").startsWith("/S /AllUsers /PID=42 "));
    QJsonArray noDigest{QJsonObject{{"name", "Krumb-macos-arm64-v1.0.0.zip"}, {"browser_download_url", "https://example.org/x"}}};
    CHECK(!UpdateInstaller::pick(noDigest, "macos", "arm64", false).valid()); // nothing to check it against: not installed

    {                       // A download the user cancels is not a failure (no warning, no browser), and leaves nothing behind
        QTcpServer stalled; // accepts and never answers
        CHECK(stalled.listen(QHostAddress::LocalHost));
        const auto folders = [] { return QDir(QDir::tempPath()).entryList({"pxs-update-*"}, QDir::Dirs); };
        const QStringList before = folders();
        QWidget owner;
        UpdateInstaller installer;
        QSignalSpy failed(&installer, &UpdateInstaller::failed), cancelled(&installer, &UpdateInstaller::cancelled);
        installer.install({"Demo.zip", QUrl(QStringLiteral("http://127.0.0.1:%1/x").arg(stalled.serverPort())), QString(64, 'a')}, &owner);
        CHECK(folders().size() == before.size() + 1);
        auto *progress = owner.findChild<QProgressDialog *>();
        auto *cancel = progress ? progress->findChild<QPushButton *>() : nullptr;
        CHECK(cancel);
        if (cancel) cancel->click();
        CHECK(cancelled.count() == 1 || cancelled.wait(3000));
        CHECK(failed.isEmpty() && folders() == before);
    }

#ifndef Q_OS_WIN
    {   // The script swaps the folders when the process has ended, brings the old one back when it cannot, and starts the new one
        QTemporaryDir dir;
        for (const char *d : {"old", "new", "work"}) CHECK(QDir(dir.path()).mkpath(d));
        for (const char *f : {"/old/v", "/new/w"}) CHECK(QFile(dir.path() + f).open(QIODevice::WriteOnly));
        QFile script(dir.path() + "/swap.sh");
        CHECK(script.open(QIODevice::WriteOnly));
        script.write(UpdateInstaller::swapScript().toUtf8());
        script.close();
        QProcess p;
        p.start("/bin/sh", {script.fileName(), "999999", dir.path() + "/old", dir.path() + "/new", dir.path() + "/work", "/usr/bin/true"});
        CHECK(p.waitForFinished(10000) && p.exitCode() == 0);
        CHECK(QFile::exists(dir.path() + "/old/w") && !QFile::exists(dir.path() + "/old/v"));
        CHECK(!QFile::exists(dir.path() + "/old.old") && !QDir(dir.path() + "/work").exists());

        QDir(dir.path()).mkpath("work");
        QProcess q; // the new one is missing: the old one stays
        q.start("/bin/sh", {script.fileName(), "999999", dir.path() + "/old", dir.path() + "/absent", dir.path() + "/work", "/usr/bin/true"});
        CHECK(q.waitForFinished(10000));
        CHECK(QFile::exists(dir.path() + "/old/w") && !QFile::exists(dir.path() + "/old.old"));

        const QString current = dir.filePath("Demo 0.3.3.app");
        const QString next = dir.filePath("Demo 0.3.4.app");
        const QString staged = dir.filePath("work/Demo 0.3.4.app");
        CHECK(QDir().mkpath(current) && QDir().mkpath(staged));
        CHECK(QFile(staged + "/new").open(QIODevice::WriteOnly));
        p.start("/bin/sh", {script.fileName(), "999999", current, staged, dir.filePath("work"), "/bin/echo"});
        CHECK(p.waitForFinished(10000) && p.exitCode() == 0);
        CHECK(!QFile::exists(current) && QFile::exists(next + "/new"));
        CHECK(p.readAllStandardOutput().trimmed() == next.toUtf8());

        // An existing destination must survive and the original must reopen.
        CHECK(QDir().mkpath(current) && QDir().mkpath(staged));
        p.start("/bin/sh", {script.fileName(), "999999", current, staged, dir.filePath("work"), "/bin/echo"});
        CHECK(p.waitForFinished(10000) && p.exitCode() == 0);
        CHECK(QFile::exists(current) && QFile::exists(next + "/new"));
        CHECK(p.readAllStandardOutput().trimmed() == current.toUtf8());
    }
#endif

    QMainWindow window;
    pxs::AppMenu menu({"Demo", "PixelStereo/Demo", "1.0.0"}, window.menuBar(), &window);
    menu.updates()->setAutomatic(false); // the test does not go on the network

    CHECK((titles(menu.appMenu()) == QStringList{"Settings…", "Check for Updates…", "Check for updates automatically"}));
    CHECK((titles(menu.fileMenu()) == QStringList{"New", "Open…", "Open Recent", "Close", "Save", "Save As…"}));
    CHECK(menu.appMenu()->title() == "Demo");

    QSignalSpy settings(&menu, &pxs::AppMenu::settingsRequested), save(&menu, &pxs::AppMenu::saveRequested),
        recent(&menu, &pxs::AppMenu::openRecentRequested);
    menu.appMenu()->actions().at(0)->trigger();
    CHECK(settings.count() == 1);
    for (QAction *a : menu.fileMenu()->actions()) if (a->text() == "Save") a->trigger();
    CHECK(save.count() == 1);

    menu.setDocumentOpen(false);
    for (QAction *a : menu.fileMenu()->actions()) if (a->text() == "Save") CHECK(!a->isEnabled());
    menu.setDocumentOpen(true);

    CHECK(menu.recentFiles().isEmpty());
    for (QAction *a : menu.fileMenu()->actions()) if (a->text() == "Open Recent") CHECK(!a->isEnabled());
    const QString first = QDir::temp().absoluteFilePath("a.pxs");
    const QString second = QDir::temp().absoluteFilePath("b.pxs");
    menu.addRecentFile(first);
    menu.addRecentFile(second);
    menu.addRecentFile(first);
    CHECK((menu.recentFiles() == QStringList{first, second}));
    QMenu *openRecent = nullptr;
    for (QAction *a : menu.fileMenu()->actions()) if (a->text() == "Open Recent") openRecent = a->menu();
    CHECK(openRecent && openRecent->actions().at(0)->text() == "a.pxs");
    CHECK(openRecent->toolTipsVisible() && openRecent->actions().at(0)->toolTip() == first);
    openRecent->actions().at(1)->trigger();
    CHECK(recent.count() == 1 && recent.at(0).at(0).toString() == second);
    menu.clearRecentFiles();
    CHECK(menu.recentFiles().isEmpty());

    QSettings().clear();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
