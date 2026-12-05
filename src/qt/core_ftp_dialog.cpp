#include "core_ftp_dialog.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>
#include <memory>

namespace {
QByteArray curlValue(QByteArray value) {
    return '"' + value.replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", "\\n").replace("\r", "\\r") + '"';
}

class FtpDialog final : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(CoreFtpDialog)
public:
    FtpDialog(QWidget *parent, const CoreFtpSettings &settings)
        : QDialog(parent), settings_(settings), program_(QStandardPaths::findExecutable(QStringLiteral("curl"))) {
        setWindowTitle(tr("FTP catalog"));
        resize(480, 340);
        auto *layout = new QVBoxLayout(this);
        status_ = new QLabel(this);
        status_->setTextFormat(Qt::PlainText);
        layout->addWidget(status_);
        files_ = new QListWidget(this);
        layout->addWidget(files_, 1);
        auto *buttons = new QHBoxLayout;
        refresh_ = new QPushButton(tr("Refresh"), this);
        open_ = new QPushButton(tr("Open on website"), this);
        save_ = new QPushButton(tr("Save file"), this);
        auto *close = new QPushButton(tr("Close"), this);
        for (auto *button : {refresh_, open_, save_, close}) buttons->addWidget(button);
        layout->addLayout(buttons);

        root_ = QUrl(settings.host.contains("://") ? settings.host : QStringLiteral("ftp://") + settings.host);
        root_.setUserInfo(QString());
        root_.setQuery(QString());
        root_.setFragment(QString());
        if (settings.port > 0) root_.setPort(settings.port);
        auto folder = settings.folder.isEmpty() ? QStringLiteral("/") : settings.folder;
        if (!folder.startsWith(u'/')) folder.prepend(u'/');
        if (!folder.endsWith(u'/')) folder.append(u'/');
        root_.setPath(folder);
        site_ = QUrl(settings.site);

        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        connect(refresh_, &QPushButton::clicked, this, [this] { listing(); });
        connect(save_, &QPushButton::clicked, this, [this] { download(); });
        connect(open_, &QPushButton::clicked, this, [this] {
            if (auto *item = files_->currentItem()) {
                auto url = site_;
                auto path = url.path();
                if (!path.endsWith(u'/')) path += u'/';
                url.setPath(path + item->text());
                QDesktopServices::openUrl(url);
            }
        });
        connect(files_, &QListWidget::currentItemChanged, this, [this] { updateButtons(); });
        connect(&process_, &QProcess::readyReadStandardOutput, this, [this] { consume(); });
        connect(&process_, &QProcess::readyReadStandardError, this, [this] { process_.readAllStandardError(); });
        connect(&process_, &QProcess::started, this, [this] {
            if (!settings_.user.isEmpty() || !settings_.password.isEmpty())
                process_.write("user = " + curlValue((settings_.user + u':' + settings_.password).toUtf8()) + '\n');
            process_.closeWriteChannel();
        });
        connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) finish(false);
        });
        connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
            consume();
            finish(exit == QProcess::NormalExit && code == 0 && !writeError_);
        });
        if (program_.isEmpty()) status_->setText(tr("The curl executable was not found."));
        else if (!validRoot()) status_->setText(tr("Enter a valid FTP host and port in the element properties."));
        else listing();
        updateButtons();
    }

    ~FtpDialog() override {
        disconnect(&process_, nullptr, this, nullptr);
        if (process_.state() != QProcess::NotRunning) {
            process_.kill();
            process_.waitForFinished(1000);
        }
    }

private:
    bool validRoot() const {
        return root_.isValid() && !root_.host().isEmpty() && (root_.scheme() == "ftp" || root_.scheme() == "ftps");
    }

    void updateButtons() {
        const bool available = !busy_ && !program_.isEmpty() && validRoot();
        refresh_->setEnabled(available);
        save_->setEnabled(available && files_->currentItem());
        open_->setEnabled(!busy_ && files_->currentItem() && !site_.host().isEmpty() &&
                          (site_.scheme() == "http" || site_.scheme() == "https"));
    }

    void start(const QUrl &url, bool list) {
        busy_ = true;
        writeError_ = false;
        data_.clear();
        status_->setText(list ? tr("Loading the folder…") : tr("Downloading the file…"));
        updateButtons();
        QStringList args{"-q", "--config", "-", "--silent", "--show-error", "--fail", "--connect-timeout", "10",
                         "--max-time", list ? "30" : "300", "--proto", "=ftp,ftps"};
        if (list) args.append("--list-only");
        args.append({"--url", url.toString(QUrl::FullyEncoded)});
        process_.start(program_, args);
    }

    void listing() { if (!busy_ && validRoot() && !program_.isEmpty()) start(root_, true); }

    void download() {
        auto *item = files_->currentItem();
        if (!item || busy_) return;
        const auto name = item->text();
        const auto path = QFileDialog::getSaveFileName(this, tr("Save FTP file"), name);
        if (path.isEmpty()) return;
        destination_ = std::make_unique<QSaveFile>(path);
        if (!destination_->open(QIODevice::WriteOnly)) { finish(false); return; }
        auto url = root_;
        url.setPath(root_.path() + name);
        start(url, false);
    }

    void consume() {
        const auto chunk = process_.readAllStandardOutput();
        if (destination_) {
            if (!writeError_ && destination_->write(chunk) != chunk.size()) writeError_ = true;
        } else if (data_.size() + chunk.size() <= 1024 * 1024) data_ += chunk;
        else writeError_ = true;
        if (writeError_ && process_.state() != QProcess::NotRunning) process_.kill();
    }

    void finish(bool success) {
        const bool wasDownload = bool(destination_);
        if (wasDownload) {
            if (success) success = destination_->commit();
            destination_.reset();
        } else if (success) {
            files_->clear();
            for (const auto &line : QString::fromUtf8(data_).split(u'\n')) {
                const auto name = line.endsWith(u'\r') ? line.chopped(1) : line;
                if (name.isEmpty() || name == "." || name == ".." || name.contains(u'/') ||
                    name.contains(u'\\') || name.contains(QChar::Null)) continue;
                files_->addItem(name);
            }
        }
        busy_ = false;
        status_->setText(success ? (wasDownload ? tr("File saved.") : tr("%1 entries").arg(files_->count()))
                                 : tr("The FTP operation failed."));
        updateButtons();
    }

    CoreFtpSettings settings_;
    QString program_;
    QUrl root_, site_;
    QLabel *status_;
    QListWidget *files_;
    QPushButton *refresh_, *open_, *save_;
    QProcess process_;
    QByteArray data_;
    std::unique_ptr<QSaveFile> destination_;
    bool busy_ = false, writeError_ = false;
};
}

void openCoreFtp(QWidget *parent, const CoreFtpSettings &settings) {
    FtpDialog dialog(parent, settings);
    dialog.exec();
}
