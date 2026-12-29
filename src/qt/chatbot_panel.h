#pragma once

#include <QJsonArray>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QUrl>
#include <QWidget>
#include "mcp_server.h"

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QNetworkAccessManager;
class QNetworkReply;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

class ChatbotPanel final : public QWidget {
    Q_OBJECT
public:
    explicit ChatbotPanel(std::function<QString()> activeScheme, std::function<QString()> workspace,
                          McpIdeHandler ide, QWidget *parent = nullptr);

protected:
    void changeEvent(QEvent *event) override;

private:
    struct Model {
        QString provider, id;
        QUrl base;
        QString identity() const;
    };
    void openSettings();
    void discover();
    void updateModelList();
    void send();
    void sendTurn(QJsonArray messages, int round, bool withTools);
    QString executeTool(const QJsonObject &call);
    void finishTurn(const QString &error = {});
    void clearConversation();
    void appendMessage(const QString &text, bool user);
    void updateMessageColors();
    void saveModels() const;
    QByteArray credential(const Model &model) const;
    QNetworkReply *request(const QUrl &url, const QByteArray &key, int timeout, const QByteArray &body = {});

    std::function<QString()> activeScheme_, workspace_;
    McpIdeHandler ide_;
    QNetworkAccessManager *network_;
    QPointer<QNetworkReply> pending_;
    QComboBox *model_;
    QToolButton *settingsButton_;
    QPushButton *send_, *cancel_, *clear_;
    QCheckBox *attach_;
    QScrollArea *history_;
    QWidget *transcript_;
    QVBoxLayout *transcriptLayout_;
    QPlainTextEdit *prompt_;
    QLabel *status_;
    QList<Model> manual_, detected_, listed_;
    QHash<QUrl, QByteArray> keys_;
    QList<QPointer<QNetworkReply>> probes_;
    QJsonArray messages_;
    Model activeModel_;
    QString preferredModel_, conversationModel_, turnText_, turnContent_, turnWorkspace_;
    bool busy_ = false, canceled_ = false, turnAttached_ = false;
    bool rescan_ = false;
};
