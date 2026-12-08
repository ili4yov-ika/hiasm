#pragma once

#include <QClipboard>
#include <QDateTime>
#include <QDialog>
#include <QGuiApplication>
#include <QHeaderView>
#include <QPointer>
#include <QPushButton>
#include <QTextEdit>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace HiasmHelpers {

class DebugWindow final : public QDialog {
public:
    explicit DebugWindow(QWidget *owner) : QDialog(owner, Qt::Tool) {
        setObjectName(QStringLiteral("hiasmDebugMonitor"));
        setWindowTitle(tr("Debug"));
        resize(480, 200);
        table_ = new QTreeWidget(this);
        table_->setRootIsDecorated(false);
        table_->setHeaderLabels({tr("Point"), tr("Value"), tr("Type"), tr("Count")});
        table_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
        auto *copy = new QPushButton(tr("Copy"), this);
        auto *showLog = new QPushButton(tr("Log"), this);
        auto *buttons = new QHBoxLayout;
        buttons->addWidget(copy);
        buttons->addWidget(showLog);
        buttons->addStretch();
        auto *layout = new QVBoxLayout(this);
        layout->addWidget(table_, 1);
        layout->addLayout(buttons);
        connect(copy, &QPushButton::clicked, this, [this] {
            if (const auto *row = table_->currentItem()) QGuiApplication::clipboard()->setText(row->text(1));
        });
        connect(showLog, &QPushButton::clicked, this, [this] {
            const auto *row = table_->currentItem();
            if (!row) return;
            QDialog dialog(this);
            dialog.setWindowTitle(row->text(0));
            auto *layout = new QVBoxLayout(&dialog);
            auto *log = new QTextEdit(&dialog);
            log->setReadOnly(true);
            log->setPlainText(row->data(0, Qt::UserRole).toStringList().join(u'\n'));
            layout->addWidget(log);
            dialog.resize(520, 260);
            dialog.exec();
        });
        show();
    }

    QTreeWidgetItem *row(const QString &name) {
        return name.isEmpty() ? nullptr : new QTreeWidgetItem(table_, {name, {}, {}, QStringLiteral("0")});
    }

    void mark(QTreeWidgetItem *row, const QVariantList &payload, int delay, int maxLog, const QString &format, bool sync) {
        if (!row) return;
        const auto first = payload.value(0);
        const bool multiple = payload.size() > 1;
        QStringList values;
        for (const auto &value : payload) values.append(value.toString());
        const auto text = multiple ? values.join(QStringLiteral(" | ")) : first.toString();
        int type = 0;
        if (first.isValid()) {
            switch (first.typeId()) {
            case QMetaType::QString: type = 2; break;
            case QMetaType::Float: case QMetaType::Double: type = 7; break;
            default: if (first.canConvert<qlonglong>()) type = 1; break;
            }
        }
        row->setText(1, text);
        row->setText(2, multiple ? tr("Multiple values") : QString::fromLatin1(first.typeName()));
        row->setText(3, QString::number(row->text(3).toULongLong() + 1));
        if (maxLog > 0) {
            auto line = format;
            line.replace(QStringLiteral("%time"), QTime::currentTime().toString(QStringLiteral("HH:mm:ss")));
            line.replace(QStringLiteral("%type"), QString::number(type));
            line.replace(QStringLiteral("%data"), text);
            auto log = row->data(0, Qt::UserRole).toStringList();
            while (log.size() >= maxLog) log.removeFirst();
            log.append(line);
            row->setData(0, Qt::UserRole, log);
        }
        if (delay <= 0) return;
        const auto until = QDateTime::currentMSecsSinceEpoch() + delay;
        row->setData(0, Qt::UserRole + 1, until);
        row->setBackground(0, palette().highlight().color().lighter(160));
        const auto index = table_->indexFromItem(row);
        QTimer::singleShot(delay, this, [this, index = QPersistentModelIndex(index), until] {
            if (!index.isValid()) return;
            auto *item = table_->itemFromIndex(index);
            if (item->data(0, Qt::UserRole + 1).toLongLong() == until) item->setBackground(0, QBrush());
        });
        if (sync) {
            table_->viewport()->repaint();
            QThread::msleep(unsigned(delay));
        }
    }

private:
    QTreeWidget *table_;
};

class DebugPoint final : public QObject {
public:
    DebugPoint(QWidget &owner, int id, const QString &event, const QString &value, const QString &query,
               int delay, int maxLog, QString format, bool sync)
        : QObject(&owner), delay_(qBound(0, delay, 60000)), maxLog_(qBound(0, maxLog, 65536)),
          format_(std::move(format)), sync_(sync) {
        setObjectName(QStringLiteral("debugPoint%1").arg(id));
        if (event.isEmpty() && value.isEmpty() && query.isEmpty()) return;
        // A form has one monitor, while each element keeps its own rows and history.
        for (QObject *child : owner.children())
            if (auto *monitor = dynamic_cast<DebugWindow *>(child)) { monitor_ = monitor; break; }
        if (!monitor_) monitor_ = new DebugWindow(&owner);
        rows_[0] = monitor_->row(event);
        rows_[1] = monitor_->row(value);
        rows_[2] = monitor_->row(query);
    }

    ~DebugPoint() override {
        if (monitor_)
            for (auto *row : rows_) delete row;
    }

    void record(int channel, const QVariantList &payload) {
        if (monitor_) monitor_->mark(rows_[channel], payload, delay_, maxLog_, format_, sync_);
    }

    static DebugPoint *find(QWidget &owner, int id) {
        return static_cast<DebugPoint *>(owner.findChild<QObject *>(QStringLiteral("debugPoint%1").arg(id), Qt::FindDirectChildrenOnly));
    }

private:
    QPointer<DebugWindow> monitor_;
    QTreeWidgetItem *rows_[3]{};
    int delay_, maxLog_;
    QString format_;
    bool sync_;
};

} // namespace HiasmHelpers
