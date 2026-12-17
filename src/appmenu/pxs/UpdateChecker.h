#pragma once

// Is there a newer release? The answer comes from the latest release of the application's repository on GitHub
// (https://api.github.com/repos/<owner>/<name>/releases/latest). Nothing is downloaded or installed here: the user is sent to the release.

#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;
class QWidget;

namespace pxs {

class UpdateChecker : public QObject {
    Q_OBJECT
public:
    UpdateChecker(QString repo, QString currentVersion, QObject *parent = nullptr);

    // Ask now. The result arrives as one of the signals below; with `userAsked` the dialog tells even when there is nothing to say.
    void check(QWidget *window, bool userAsked);

    // Ask on start-up, at most once a day, when the user left "automatic" on (it is on until they say otherwise).
    void checkInBackground(QWidget *window);

    bool automatic() const;
    void setAutomatic(bool on);

    // true when `latest` is a higher version than `current`: "v1.10.0" over "1.9.2"; text after the numbers ("-beta") ranks below the plain release.
    static bool isNewer(const QString &latest, const QString &current);

signals:
    void updateAvailable(const QString &version, const QUrl &page);
    void upToDate();
    void failed(const QString &reason);

private:
    QString m_repo;
    QString m_current;
    QNetworkAccessManager *m_net;
    QNetworkReply *m_reply = nullptr;
};

} // namespace pxs
