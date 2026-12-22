#pragma once

#include <QPainter>
#include <QPlainTextEdit>
#include <QTextBlock>

class SourceEditor final : public QPlainTextEdit {
public:
    explicit SourceEditor(QWidget *parent = nullptr) : QPlainTextEdit(parent), gutter_(this) {
        gutter_.setObjectName(QStringLiteral("sourceLineNumbers"));
        gutter_.hide();
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutter(); });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &area, int dy) {
            if (dy) gutter_.scroll(0, dy);
            else gutter_.update(0, area.y(), gutter_.width(), area.height());
        });
    }

    void setDisplayOptions(bool lineNumbers, int indent) {
        lineNumbers_ = lineNumbers;
        indent_ = indent;
        updateGutter();
    }

protected:
    void resizeEvent(QResizeEvent *event) override {
        QPlainTextEdit::resizeEvent(event);
        updateGutter();
    }

private:
    class Gutter final : public QWidget {
    public:
        explicit Gutter(SourceEditor *editor) : QWidget(editor), editor_(editor) {}

    protected:
        void paintEvent(QPaintEvent *) override {
            QPainter painter(this);
            painter.fillRect(rect(), editor_->palette().brush(QPalette::AlternateBase));
            painter.setFont(editor_->font());
            painter.setPen(editor_->palette().color(QPalette::Text));
            const auto viewOffset = editor_->contentOffset();
            for (auto block = editor_->firstVisibleBlock(); block.isValid(); block = block.next()) {
                const int y = qRound(editor_->blockBoundingGeometry(block).top() + viewOffset.y());
                if (y >= height()) break;
                if (block.isVisible()) painter.drawText(0, y, width() - 6, editor_->fontMetrics().height(),
                                                        Qt::AlignRight, QString::number(block.blockNumber() + 1));
            }
        }

    private:
        SourceEditor *editor_;
    };

    void updateGutter() {
        const int width = lineNumbers_ ? fontMetrics().horizontalAdvance(QString::number(blockCount())) + 12 : 0;
        if (viewportMargins().left() != width + indent_) setViewportMargins(width + indent_, 0, 0, 0);
        const auto bounds = contentsRect();
        gutter_.setGeometry(bounds.x(), bounds.y(), width, bounds.height());
        gutter_.setVisible(lineNumbers_);
        gutter_.update();
    }

    Gutter gutter_;
    bool lineNumbers_ = false;
    int indent_ = 0;
};
