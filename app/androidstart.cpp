// Android start screen: touch-sized Qt Widgets dialog for server address and BYOND sign-in.
// The password lives only in memory for one signIn() call and is never saved or logged. Settings store only the
// server address and account name under <AppDataLocation>/settings.ini.
#include "app/androidstart.h"
#include "account/keyblock.h"
#include "account/login.h"
#include "account/records.h"
#include "pager/signin.h"
#include "pager/target.h"
#include <QCloseEvent>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QThread>
#include <QVBoxLayout>
#include <cstdio>
#include <memory>
#include <string>

namespace fugue::app {
namespace {

QString savedAccountSpelling(const QString& keyPath, const std::string& account) {
    QFile f(keyPath);
    if (f.open(QIODevice::ReadOnly)) {
        const std::string raw = f.readAll().toStdString();
        for (const std::string& name : account::keyNames(raw))
            if (account::ckey(name) == account::ckey(account)) return QString::fromStdString(name);
    }
    return QString::fromStdString(account);
}

class AndroidStartDialog : public QDialog {
public:
    explicit AndroidStartDialog(const QString& stateDir, QWidget* parent = nullptr)
        : QDialog(parent), stateDir_(stateDir), settingsPath_(QDir(stateDir).filePath("settings.ini")),
          keyTxtPath_(QDir(stateDir).filePath("key.txt")) {
        QDir().mkpath(stateDir_);
        setWindowTitle(QStringLiteral("Fugue"));
        setModal(true);
        setMinimumWidth(320);

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 18, 18, 18);
        layout->setSpacing(10);

        auto* title = new QLabel(QStringLiteral("Fugue"), this);
        QFont titleFont = title->font();
        titleFont.setBold(true);
        titleFont.setPointSizeF(titleFont.pointSizeF() * 1.35);
        title->setFont(titleFont);
        layout->addWidget(title);

        auto* subtitle = new QLabel(QStringLiteral("Connect to a BYOND server"), this);
        subtitle->setWordWrap(true);
        layout->addWidget(subtitle);

        layout->addWidget(new QLabel(QStringLiteral("Server address"), this));
        serverEdit_ = new QLineEdit(this);
        serverEdit_->setPlaceholderText(QStringLiteral("host:port"));
        serverEdit_->setMinimumHeight(42);
        layout->addWidget(serverEdit_);

        layout->addWidget(new QLabel(QStringLiteral("BYOND account"), this));
        accountEdit_ = new QLineEdit(this);
        accountEdit_->setPlaceholderText(QStringLiteral("Your BYOND key (ckey)"));
        accountEdit_->setInputMethodHints(Qt::ImhNoAutoUppercase | Qt::ImhNoPredictiveText);
        accountEdit_->setMinimumHeight(42);
        layout->addWidget(accountEdit_);

        layout->addWidget(new QLabel(QStringLiteral("Password"), this));
        passEdit_ = new QLineEdit(this);
        passEdit_->setEchoMode(QLineEdit::Password);
        passEdit_->setPlaceholderText(QStringLiteral("Not saved; only sent to BYOND to sign in"));
        passEdit_->setMinimumHeight(42);
        layout->addWidget(passEdit_);

        auto* note = new QLabel(
            QStringLiteral("Note: /vg/station requires a BYOND account. Guest connections may be refused or limited."),
            this);
        note->setWordWrap(true);
        note->setStyleSheet(QStringLiteral("color: #555555;"));
        layout->addWidget(note);

        status_ = new QLabel(this);
        status_->setWordWrap(true);
        status_->setMinimumHeight(24);
        layout->addWidget(status_);

        signInBtn_ = new QPushButton(QStringLiteral("Sign in and connect"), this);
        signInBtn_->setDefault(true);
        signInBtn_->setMinimumHeight(46);
        layout->addWidget(signInBtn_);

        guestBtn_ = new QPushButton(QStringLiteral("Play as guest"), this);
        guestBtn_->setMinimumHeight(44);
        layout->addWidget(guestBtn_);

        cancelBtn_ = new QPushButton(QStringLiteral("Cancel"), this);
        cancelBtn_->setMinimumHeight(44);
        layout->addWidget(cancelBtn_);

        QSettings settings(settingsPath_, QSettings::IniFormat);
        QString server = settings.value(QStringLiteral("server"), QStringLiteral("game.ss13.moe:7777")).toString();
        if (server.trimmed().isEmpty()) server = QStringLiteral("game.ss13.moe:7777");
        serverEdit_->setText(server);
        accountEdit_->setText(settings.value(QStringLiteral("account")).toString());

        connect(signInBtn_, &QPushButton::clicked, this, [this] { submitSignIn(); });
        connect(guestBtn_, &QPushButton::clicked, this, [this] { submitGuest(); });
        connect(cancelBtn_, &QPushButton::clicked, this, [this] { reject(); });
        connect(passEdit_, &QLineEdit::returnPressed, this, [this] { submitSignIn(); });
    }

    ~AndroidStartDialog() override {
        clearPassword();
        if (signThread_) {
            if (signThread_->isRunning()) signThread_->wait();
            delete signThread_;
            signThread_ = nullptr;
        }
    }

    AndroidStartResult result() const { return result_; }

    void reject() override {
        if (busy_) return;
        clearPassword();
        QDialog::reject();
    }

protected:
    void closeEvent(QCloseEvent* e) override {
        if (busy_) {
            e->ignore();
            return;
        }
        clearPassword();
        QDialog::closeEvent(e);
    }

private:
    void clearPassword() { passEdit_->clear(); }

    void showError(const QString& text) {
        status_->setStyleSheet(QStringLiteral("color: #b00020;"));
        status_->setText(text);
    }

    void setBusy(bool busy) {
        busy_ = busy;
        serverEdit_->setEnabled(!busy);
        accountEdit_->setEnabled(!busy);
        passEdit_->setEnabled(!busy);
        signInBtn_->setEnabled(!busy);
        guestBtn_->setEnabled(!busy);
        cancelBtn_->setEnabled(!busy);
        if (busy) {
            status_->setStyleSheet(QStringLiteral("color: #333333;"));
            status_->setText(QStringLiteral("Signing in to BYOND..."));
        }
    }

    void saveSettings(const std::string& target, const QString& account) {
        QSettings settings(settingsPath_, QSettings::IniFormat);
        settings.setValue(QStringLiteral("server"), QString::fromStdString(target));
        settings.setValue(QStringLiteral("account"), account.trimmed());
        settings.sync();
    }

    bool parseServer(std::string* target) {
        std::string err;
        auto parsed = pager::parseTarget(serverEdit_->text().trimmed().toStdString(), &err);
        if (!parsed) {
            showError(QString::fromStdString(err));
            return false;
        }
        *target = *parsed;
        return true;
    }

    void submitGuest() {
        if (busy_) return;
        std::string target;
        if (!parseServer(&target)) return;
        clearPassword();
        saveSettings(target, accountEdit_->text().trimmed());
        result_.action = AndroidStartResult::Guest;
        result_.target = target;
        result_.account.clear();
        result_.keyTxtPath = keyTxtPath_.toStdString();
        accept();
    }

    void submitSignIn() {
        if (busy_) return;
        std::string target;
        if (!parseServer(&target)) return;
        const QString accountText = accountEdit_->text().trimmed();
        if (accountText.isEmpty()) {
            showError(QString::fromStdString(pager::plainSignInMessage(pager::SignInFailure::MissingInput)));
            return;
        }
        const std::string account = accountText.toStdString();
        const std::string keyPath = keyTxtPath_.toStdString();
        if (passEdit_->text().isEmpty()) {
            std::string why;
            if (QFileInfo::exists(keyTxtPath_) &&
                account::mintLocalAccountLogin(account, keyPath, "", &why).has_value()) {
                const QString spelled = savedAccountSpelling(keyTxtPath_, account);
                qputenv("FUGUE_KEYTXT", keyTxtPath_.toUtf8());
                saveSettings(target, spelled);
                result_.action = AndroidStartResult::Connect;
                result_.target = target;
                result_.account = spelled.toStdString();
                result_.keyTxtPath = keyPath;
                accept();
                return;
            }
            showError(QStringLiteral("No saved sign-in for this account. Enter your BYOND password."));
            return;
        }

        // Run the blocking hub sign-in off the UI thread; keep the password only in this one worker's memory.
        auto secret = std::make_shared<std::string>(passEdit_->text().toStdString());
        passEdit_->clear();
        auto result = std::make_shared<pager::SignInResult>();
        setBusy(true);
        QThread* thread = QThread::create([account, keyPath, secret, result]() {
            *result = pager::signIn(account, *secret, keyPath);
            secret->assign(secret->size(), '\0');
        });
        signThread_ = thread;
        connect(thread, &QThread::finished, this, [this, thread, result, target]() {
            if (signThread_ == thread) signThread_ = nullptr;
            thread->deleteLater();
            const pager::SignInResult r = *result;
            if (!r.ok) {
                setBusy(false);
                showError(QString::fromStdString(pager::plainSignInMessage(r.failure)));
                return;
            }
            const QString keyPath = QString::fromStdString(r.keyTxtPath.empty() ? keyTxtPath_.toStdString()
                                                                                 : r.keyTxtPath);
            qputenv("FUGUE_KEYTXT", keyPath.toUtf8());
            saveSettings(target, QString::fromStdString(r.account));
            result_.action = AndroidStartResult::Connect;
            result_.target = target;
            result_.account = r.account;
            result_.keyTxtPath = keyPath.toStdString();
            setBusy(false);
            accept();
        });
        thread->start();
    }

    QString stateDir_;
    QString settingsPath_;
    QString keyTxtPath_;
    QLineEdit* serverEdit_ = nullptr;
    QLineEdit* accountEdit_ = nullptr;
    QLineEdit* passEdit_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* signInBtn_ = nullptr;
    QPushButton* guestBtn_ = nullptr;
    QPushButton* cancelBtn_ = nullptr;
    QThread* signThread_ = nullptr;
    bool busy_ = false;
    AndroidStartResult result_;
};

}  // namespace

AndroidStartResult runAndroidStartDialog(const QString& stateDir) {
    AndroidStartDialog dialog(stateDir);
    dialog.exec();
    return dialog.result();
}

}  // namespace fugue::app
