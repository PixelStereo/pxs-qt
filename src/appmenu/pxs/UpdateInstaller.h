#pragma once

// Download a release of the application, check it against the SHA-256 GitHub announces for the file, and replace the running application
// with it when this one has quit (then start the new one):
//   macOS    Name-macos-<arm64|x64>-<tag>.zip   the .app inside replaces the running bundle
//   Linux    Name-linux-<arm64|x64>-<tag>.AppImage   replaces the AppImage that runs ($APPIMAGE)
//   Windows  Name-windows-x64-<tag>-Setup.exe   run silently (/S)
// Where the application cannot replace itself (a folder it may not write, a Linux build that is not an AppImage), there is no asset to
// pick and the user is sent to the release page.

#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QUrl>

class QWidget;

namespace pxs {

struct ReleaseAsset {
    QString name;
    QUrl url;
    QString sha256; // lowercase hex
    bool valid() const { return !name.isEmpty() && url.isValid() && sha256.size() == 64; }
};

class UpdateInstaller : public QObject {
    Q_OBJECT
public:
    explicit UpdateInstaller(QObject *parent = nullptr) : QObject(parent) {}

    // The file of `assets` (the "assets" of a GitHub release) that replaces this application, or an invalid one. `os` is "macos", "linux"
    // or "windows", `arch` "arm64" or "x64"; `appImage` says this Linux build is an AppImage.
    static ReleaseAsset pick(const QJsonArray &assets, const QString &os, const QString &arch, bool appImage);
    // The same for the machine this runs on, empty when it cannot replace itself where it is.
    static ReleaseAsset pickForThisMachine(const QJsonArray &assets);

    // Download, check, and arrange the replacement for when the application has quit; then close its windows. On failure, tells why; what the
    // user stopped (the download's Cancel, a window that stays open) is `cancelled`, not a failure.
    void install(const ReleaseAsset &asset, QWidget *window);

    // The script that waits for the process `$1` to end (it gives up after two minutes), swaps `$2` for `$3` (the old one comes back if
    // that fails), starts `$5` with `$2` as its argument and removes the folder `$4`.
    static QString swapScript();

signals:
    void failed(const QString &reason);
    void cancelled();

private:
    void finish(const QString &file);
};

} // namespace pxs
