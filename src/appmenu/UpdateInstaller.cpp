#include <pxs/UpdateInstaller.h>

#include <QApplication>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcess>
#include <QProgressDialog>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryDir>

namespace pxs {

namespace {

// A document can veto close while prompting for unsaved changes.
[[maybe_unused]] bool closeForUpdate()
{
    QApplication::closeAllWindows();
    for (const auto *window : QApplication::topLevelWidgets())
        if (window->isVisible() && window->windowType() != Qt::ToolTip) return false;
    return true;
}

QString thisArch()
{
    const QString cpu = QSysInfo::currentCpuArchitecture();
    return cpu.contains("arm", Qt::CaseInsensitive) ? "arm64" : "x64";
}

QString thisOs()
{
#if defined(Q_OS_MACOS)
    return "macos";
#elif defined(Q_OS_WIN)
    return "windows";
#else
    return "linux";
#endif
}

#ifdef Q_OS_MACOS
QString runningBundle() // .../Name.app
{
    QDir dir(QCoreApplication::applicationDirPath()); // .../Name.app/Contents/MacOS
    dir.cdUp();
    dir.cdUp();
    return dir.absolutePath();
}
#endif

} // namespace

ReleaseAsset UpdateInstaller::pick(const QJsonArray &assets, const QString &os, const QString &arch, bool appImage)
{
    QString suffix, middle;
    if (os == "macos") { suffix = ".zip"; middle = "-macos-" + arch + "-"; }
    else if (os == "linux") { if (!appImage) return {}; suffix = ".AppImage"; middle = "-linux-" + arch + "-"; }
    else if (os == "windows") { suffix = "-Setup.exe"; middle = "-windows-" + arch + "-"; }
    else return {};

    for (const QJsonValue &v : assets) {
        const QJsonObject o = v.toObject();
        const QString name = o.value("name").toString();
        if (!name.endsWith(suffix) || !name.contains(middle)) continue;
        ReleaseAsset asset;
        asset.name = name;
        asset.url = QUrl(o.value("browser_download_url").toString());
        const QString digest = o.value("digest").toString(); // "sha256:<hex>"
        if (digest.startsWith("sha256:")) asset.sha256 = digest.mid(7).toLower();
        return asset.valid() ? asset : ReleaseAsset{};
    }
    return {};
}

ReleaseAsset UpdateInstaller::pickForThisMachine(const QJsonArray &assets)
{
    const QString os = thisOs();
    bool appImage = false;
#ifdef Q_OS_LINUX
    appImage = !qEnvironmentVariable("APPIMAGE").isEmpty();
#endif
#ifdef Q_OS_MACOS
    if (!QFileInfo(QFileInfo(runningBundle()).absolutePath()).isWritable()) return {}; // the folder of the application is not ours
#endif
    return pick(assets, os, thisArch(), appImage);
}

QString UpdateInstaller::swapScript()
{
    return QStringLiteral(R"(#!/bin/sh
i=0
while kill -0 "$1" 2>/dev/null; do
  i=$((i + 1))
  if [ "$i" -gt 600 ]; then rm -rf "$4"; exit 1; fi
  sleep 0.2
done
# macOS bundles can include the version in their name.
target="$2"
case "$3" in
  *.app) target="${2%/*}/${3##*/}" ;;
esac
launch="$2"
if [ ! -e "$2.old" ] && [ ! -L "$2.old" ] && mv "$2" "$2.old"; then
  if [ ! -e "$target" ] && [ ! -L "$target" ] && mv "$3" "$target"; then
    launch="$target"
    rm -rf "$2.old"
  else
    mv "$2.old" "$2"
  fi
fi
rm -rf "$4"
"$5" "$launch"
)");
}

bool UpdateInstaller::installedForThisUser(const QStringList &userInstallations, const QString &appDir)
{
    const auto clean = [](const QString &dir) { return QDir::cleanPath(QString(dir).replace('\\', '/')); };
    const QString here = clean(appDir);
    for (const QString &folder : userInstallations)
        if (!folder.isEmpty() && here.compare(clean(folder) + "/app", Qt::CaseInsensitive) == 0) return true;
    return false;
}

QString UpdateInstaller::installerArguments(bool forThisUser, qint64 pid, const QString &executable)
{
    return QStringLiteral("/S %1 /PID=%2 /RESTART=\"%3\"")
        .arg(forThisUser ? QStringLiteral("/CurrentUser") : QStringLiteral("/AllUsers"), QString::number(pid), QDir::toNativeSeparators(executable));
}

void UpdateInstaller::install(const ReleaseAsset &asset, QWidget *window)
{
    // The download goes in a folder of its own, which the script (or the failure) removes.
    auto *dir = new QTemporaryDir(QDir::tempPath() + "/pxs-update-XXXXXX");
    dir->setAutoRemove(false);
    if (!dir->isValid()) { delete dir; emit failed(tr("no temporary folder")); return; }
    const QString folder = dir->path();
    delete dir;

    auto *file = new QFile(folder + "/" + asset.name, this);
    if (!file->open(QIODevice::WriteOnly)) {
        const auto error = file->errorString();
        file->deleteLater();
        QDir(folder).removeRecursively();
        emit failed(error);
        return;
    }

    auto *net = new QNetworkAccessManager(this);
    QNetworkRequest request(asset.url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("PixelStereo-updater"));
    QNetworkReply *reply = net->get(request);

    auto *progress = new QProgressDialog(tr("Downloading %1…").arg(asset.name), tr("Cancel"), 0, 100, window);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setValue(0);
    connect(progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
    const QPointer<QProgressDialog> dialog(progress);
    connect(reply, &QNetworkReply::readyRead, this, [reply, file] {
        const auto bytes = reply->readAll();
        if (file->write(bytes) != bytes.size()) reply->abort();
    });
    connect(reply, &QNetworkReply::downloadProgress, progress, [progress](qint64 got, qint64 total) {
        if (total > 0) progress->setValue(int(got * 100 / total));
    });

    connect(reply, &QNetworkReply::finished, this, [=, this] {
        const auto bytes = reply->readAll();
        const bool written = file->error() == QFile::NoError && file->write(bytes) == bytes.size() && file->flush();
        file->close();
        if (dialog) {
            dialog->close();
            dialog->deleteLater();
        }
        const auto error = reply->error();
        const QString text = reply->errorString();
        reply->deleteLater();
        net->deleteLater();
        auto fail = [&](const QString &why) {
            QDir(folder).removeRecursively();
            file->deleteLater();
            emit failed(why);
        };
        if (!written) return fail(tr("the download could not be saved"));
        if (error == QNetworkReply::OperationCanceledError) {
            QDir(folder).removeRecursively();
            file->deleteLater();
            emit cancelled();
            return;
        }
        if (error != QNetworkReply::NoError) return fail(text);

        QFile check(file->fileName());
        QCryptographicHash hash(QCryptographicHash::Sha256);
        const bool verified = check.open(QIODevice::ReadOnly) && hash.addData(&check);
        check.close();
        if (!verified)
            return fail(tr("the download cannot be read"));
        if (QString::fromLatin1(hash.result().toHex()) != asset.sha256)
            return fail(tr("the download does not match the checksum GitHub announces"));
        const QString path = file->fileName();
        file->deleteLater();
        finish(path);
    });
}

void UpdateInstaller::finish(const QString &path)
{
    const QString folder = QFileInfo(path).absolutePath();
    const QPointer<UpdateInstaller> owner(this);
    [[maybe_unused]] auto fail = [owner, folder](const QString &why) {
        QDir(folder).removeRecursively();
        if (owner) emit owner->failed(why);
    };
    [[maybe_unused]] auto stopped = [owner, folder] {
        QDir(folder).removeRecursively();
        if (owner) emit owner->cancelled();
    };
    const QString pid = QString::number(QCoreApplication::applicationPid());
    const QString scriptPath = folder + "/swap.sh";
    // On macOS, ditto finishes after finish() returns. Keep the path alive.
    auto writeScript = [scriptPath] {
        QFile s(scriptPath);
        if (!s.open(QIODevice::WriteOnly)) return false;
        const auto script = swapScript().toUtf8();
        return s.write(script) == script.size() && s.flush()
            && s.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    };

#if defined(Q_OS_MACOS)
    // Unpack, then swap the bundle when this application has quit.
    auto *unzip = new QProcess(this);
    const QString out = folder + "/unpacked";
    connect(unzip, &QProcess::errorOccurred, this, [=](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return; // any other is followed by finished()
        unzip->deleteLater();
        const auto failHere = fail;
        failHere(tr("the download cannot be unpacked"));
    });
    connect(unzip, &QProcess::finished, this, [=](int code) {
        unzip->deleteLater();
        const auto failHere = fail;
        const auto stoppedHere = stopped;
        const QStringList apps = QDir(out).entryList({"*.app"}, QDir::Dirs);
        if (code != 0 || apps.size() != 1) return failHere(tr("the download holds no application"));
        if (!writeScript()) return failHere(tr("the update cannot be prepared"));
        if (!closeForUpdate()) return stoppedHere();
        if (!QProcess::startDetached("/bin/sh", {scriptPath, pid, runningBundle(), out + "/" + apps.first(), folder, "/usr/bin/open"}))
            return failHere(tr("the update cannot be started"));
    });
    unzip->start("/usr/bin/ditto", {"-x", "-k", path, out});
#elif defined(Q_OS_LINUX)
    const QString target = qEnvironmentVariable("APPIMAGE");
    const QString staged = target + ".new";
    if (!target.isEmpty()) QFile::remove(staged); // left by an update that did not finish: copy() writes over nothing
    if (target.isEmpty() || !QFile::copy(path, staged)) return fail(tr("the AppImage cannot be replaced"));
    const bool executable = QFile::setPermissions(staged, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner | QFileDevice::ReadGroup |
                                      QFileDevice::ExeGroup | QFileDevice::ReadOther | QFileDevice::ExeOther);
    if (!executable || !writeScript()) {
        QFile::remove(staged);
        return fail(tr("the update cannot be prepared"));
    }
    if (!closeForUpdate()) {
        QFile::remove(staged);
        return stopped();
    }
    // `$5 $2`: the new AppImage is started with its own path as its first argument, so go through env
    if (!QProcess::startDetached("/bin/sh", {scriptPath, pid, target, staged, folder, "/usr/bin/env"})) {
        QFile::remove(staged);
        return fail(tr("the update cannot be started"));
    }
#elif defined(Q_OS_WIN)
    Q_UNUSED(pid) Q_UNUSED(writeScript)
    if (!closeForUpdate()) return stopped();
    QSettings installed(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall"), QSettings::NativeFormat);
    QStringList mine;
    for (const QString &product : installed.childGroups()) mine << installed.value(product + "/InstallLocation").toString();
    QProcess installer;
    installer.setProgram(path);
    installer.setNativeArguments(installerArguments(installedForThisUser(mine, QCoreApplication::applicationDirPath()),
                                                    QCoreApplication::applicationPid(), QCoreApplication::applicationFilePath()));
    if (!installer.startDetached()) return fail(tr("the installer cannot be started"));
#else
    Q_UNUSED(writeScript) Q_UNUSED(pid)
    fail(tr("this system cannot update itself"));
#endif
}

} // namespace pxs
