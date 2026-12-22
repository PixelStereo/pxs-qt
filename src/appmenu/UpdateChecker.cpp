#include <pxs/UpdateChecker.h>

#include <pxs/UpdateInstaller.h>

#include <QDateTime>
#include <QDesktopServices>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QWidget>

#include <algorithm>

namespace pxs {

namespace {

constexpr auto kAutomaticKey = "updates/automatic";
constexpr auto kLastCheckKey = "updates/lastCheck";

struct Parsed {
    QList<int> numbers;
    bool prerelease = false;
};

Parsed parse(QString v)
{
    v = v.trimmed();
    if (v.startsWith('v') || v.startsWith('V')) v.remove(0, 1);
    if (const qsizetype plus = v.indexOf('+'); plus >= 0) v.truncate(plus); // "0.3.2+1+": a build after 0.3.2, not a pre-release of it
    Parsed p;
    int i = 0;
    while (i < v.size()) {
        int j = i;
        while (j < v.size() && v[j].isDigit()) ++j;
        if (j == i) break;
        p.numbers.append(v.mid(i, j - i).toInt());
        i = j;
        if (i < v.size() && v[i] == '.') ++i;
        else break;
    }
    p.prerelease = i < v.size();
    return p;
}

} // namespace

UpdateChecker::UpdateChecker(QString repo, QString currentVersion, QObject *parent)
    : QObject(parent), m_repo(std::move(repo)), m_current(std::move(currentVersion)), m_net(new QNetworkAccessManager(this))
{
}

bool UpdateChecker::isNewer(const QString &latest, const QString &current)
{
    const Parsed a = parse(latest), b = parse(current);
    const qsizetype n = std::max(a.numbers.size(), b.numbers.size());
    for (qsizetype i = 0; i < n; ++i) {
        const int x = i < a.numbers.size() ? a.numbers[i] : 0;
        const int y = i < b.numbers.size() ? b.numbers[i] : 0;
        if (x != y) return x > y;
    }
    return !a.prerelease && b.prerelease;
}

bool UpdateChecker::automatic() const
{
    return QSettings().value(kAutomaticKey, true).toBool();
}

void UpdateChecker::setAutomatic(bool on)
{
    QSettings().setValue(kAutomaticKey, on);
}

void UpdateChecker::checkInBackground(QWidget *window)
{
    if (!automatic()) return;
    QSettings settings;
    const qint64 last = settings.value(kLastCheckKey, 0).toLongLong();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (now - last < 24 * 3600) return;
    check(window, false);
}

void UpdateChecker::check(QWidget *window, bool userAsked)
{
    if (m_reply) return; // one at a time
    QNetworkRequest request(QUrl(QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(m_repo)));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("PixelStereo-updater"));
    request.setTransferTimeout(15000);
    m_reply = m_net->get(request);

    QPointer<QWidget> where(window);
    connect(m_reply, &QNetworkReply::finished, this, [this, where, userAsked] {
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        reply->deleteLater();

        auto fail = [&](const QString &reason) {
            emit failed(reason);
            if (userAsked) QMessageBox::warning(where, tr("Check for Updates"), tr("The updates could not be checked: %1").arg(reason));
        };
        if (reply->error() == QNetworkReply::ContentNotFoundError) { // a repository without a release yet
            QSettings().setValue(kLastCheckKey, QDateTime::currentSecsSinceEpoch());
            emit upToDate();
            if (userAsked) QMessageBox::information(where, tr("Check for Updates"), tr("No release is published yet."));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) return fail(reply->errorString());
        const QJsonObject release = QJsonDocument::fromJson(reply->readAll()).object();
        const QString tag = release.value("tag_name").toString();
        if (tag.isEmpty()) return fail(tr("the answer of GitHub has no version"));
        QSettings().setValue(kLastCheckKey, QDateTime::currentSecsSinceEpoch());

        if (!isNewer(tag, m_current)) {
            emit upToDate();
            if (userAsked) QMessageBox::information(where, tr("Check for Updates"), tr("You have the latest version (%1).").arg(m_current));
            return;
        }
        const QUrl page(release.value("html_url").toString());
        emit updateAvailable(tag, page);
        QMessageBox box(QMessageBox::Information, tr("Update Available"),
                        tr("Version %1 is available. You have %2.").arg(tag, m_current), QMessageBox::NoButton, where);
        const ReleaseAsset asset = UpdateInstaller::pickForThisMachine(release.value("assets").toArray());
        QAbstractButton *install = asset.valid() ? box.addButton(tr("Install and Restart"), QMessageBox::AcceptRole) : nullptr;
        QAbstractButton *download = box.addButton(tr("Open the Download Page"), install ? QMessageBox::ActionRole : QMessageBox::AcceptRole);
        box.addButton(tr("Later"), QMessageBox::RejectRole);
        box.exec();
        if (install && box.clickedButton() == install) {
            auto *installer = new UpdateInstaller(this);
            connect(installer, &UpdateInstaller::failed, this, [this, where, installer, page](const QString &reason) {
                installer->deleteLater();
                emit failed(reason);
                QMessageBox::warning(where, tr("Update"), tr("The update could not be installed: %1").arg(reason));
                QDesktopServices::openUrl(page);
            });
            connect(installer, &UpdateInstaller::cancelled, installer, &QObject::deleteLater); // the user's own choice: nothing to say
            installer->install(asset, where);
        } else if (box.clickedButton() == download) {
            QDesktopServices::openUrl(page);
        }
    });
}

} // namespace pxs
