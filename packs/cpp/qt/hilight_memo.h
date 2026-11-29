#pragma once

#include <QAbstractItemView>
#include <QCompleter>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollBar>
#include <QStringListModel>
#include <QTextBlock>
#include <QTextLayout>
#include <array>
#include <functional>
#include <optional>

class HiasmHilightMemo : public QPlainTextEdit {
public:
    explicit HiasmHilightMemo(QWidget *parent) : QPlainTextEdit(parent), completions(this), completer(&completions, this) {
        setLineWrapMode(NoWrap);
        viewport()->setMouseTracking(true);
        completer.setWidget(this);
        completer.setCaseSensitivity(Qt::CaseInsensitive);
        connect(&completer, qOverload<const QString &>(&QCompleter::activated), this, [this](QString value) {
            if (isReadOnly()) return;
            if (allowDelimiter) value = value.section(u'~', 0, 0);
            selectWord();
            replaceSelection(value);
            if (completed) completed(value);
        });
    }

    bool findReplace = false, findBack = false, findCase = false, findSpaces = false;
    bool replaceAll = false, selectFound = true, completionEnabled = true, allowDelimiter = false;
    bool substituteSpace = false, smartTabs = true, showMargin = true, autoFocus = true;
    int minWordLength = 2, completionWidth = 200, completionHeight = 200, indent = 0, marginColumn = 80, addType = 0;
    QColor marginColor = Qt::blue, linkHoverColor = Qt::red;
    QPoint found, mouse;
    std::function<void(const QString &)> addedCompletion, completed, clickedLink;
    std::function<void(int)> mouseDown, mouseMoved;

    static std::optional<QString> readText(const QString &path) {
        QFile input(path);
        if (!input.open(QIODevice::ReadOnly)) return std::nullopt;
        const auto data = input.readAll();
        if (input.error() != QFileDevice::NoError) return std::nullopt;
        return QString::fromUtf8(data);
    }

    static void writeText(const QString &path, QString text) {
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\n', QStringLiteral("\r\n"));
        QSaveFile output(path);
        const auto bytes = text.toUtf8();
        if (output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size()) output.commit();
    }

    static QPoint unpack(quint32 value) { return {int(value & 0xffffu), int(value >> 16)}; }
    static qint32 pack(QPoint point) { return qint32((quint32(quint16(point.y())) << 16) | quint16(point.x())); }
    static QPoint point(const QTextCursor &cursor) { return {cursor.positionInBlock(), cursor.blockNumber()}; }

    QTextCursor cursorAt(QPoint point) const {
        const auto block = document()->findBlockByNumber(qBound(0, point.y(), document()->blockCount() - 1));
        auto cursor = QTextCursor(block);
        cursor.setPosition(block.position() + qBound(0, point.x(), block.length() - 1));
        return cursor;
    }
    QPoint selectionPoint(int which) const {
        const auto selected = textCursor();
        QTextCursor cursor(document());
        cursor.setPosition(which == 0 ? selected.selectionStart() : which == 1 ? selected.selectionEnd() : selected.anchor());
        return point(cursor);
    }
    void setCaret(quint32 position) { setTextCursor(cursorAt(unpack(position))); showCaret(); }
    void selectEnd(quint32 position, bool begin) {
        const auto selected = textCursor();
        QTextCursor cursor(document());
        const int value = cursorAt(unpack(position)).position();
        cursor.setPosition(begin ? value : selected.selectionStart());
        cursor.setPosition(begin ? selected.selectionEnd() : value, QTextCursor::KeepAnchor);
        setTextCursor(cursor);
        showCaret();
    }
    void selectFrom(quint32 position) {
        auto cursor = cursorAt(unpack(position));
        cursor.setPosition(textCursor().position(), QTextCursor::KeepAnchor);
        setTextCursor(cursor);
        showCaret();
    }
    void showCaret() { if (autoFocus) setFocus(); ensureCursorVisible(); }
    void replaceSelection(const QString &text) {
        if (isReadOnly()) return;
        auto cursor = textCursor();
        cursor.insertText(text);
        setTextCursor(cursor);
        showCaret();
    }
    QTextCursor wordCursor(QTextCursor cursor) const { cursor.select(QTextCursor::WordUnderCursor); return cursor; }
    void selectWord() { setTextCursor(wordCursor(textCursor())); showCaret(); }
    void remember(int index) {
        if (index >= 0 && index < int(bookmarks.size())) bookmarks[size_t(index)] = textCursor();
    }
    std::optional<qint32> remembered(int index) const {
        if (index < 0 || index >= int(bookmarks.size())) return std::nullopt;
        const auto &cursor = bookmarks[size_t(index)];
        return cursor.isNull() ? 0 : pack(point(cursor));
    }
    void insertLine(int row, const QString &text) {
        if (isReadOnly() || row < 0 || row > blockCount()) return;
        auto cursor = QTextCursor(document());
        if (document()->isEmpty()) cursor.insertText(text);
        else if (row == blockCount()) {
            cursor.movePosition(QTextCursor::End);
            cursor.insertText(u'\n' + text);
        } else {
            cursor.setPosition(document()->findBlockByNumber(row).position());
            cursor.insertText(text + u'\n');
        }
    }
    void indentSelection(int symbols) {
        if (isReadOnly() || !symbols) return;
        const auto selected = textCursor();
        auto block = document()->findBlock(selected.selectionStart());
        const int last = qMax(selected.selectionStart(), selected.selectionEnd() - int(selected.hasSelection()));
        const int lastBlock = document()->findBlock(last).blockNumber();
        auto cursor = QTextCursor(document());
        const int width = qAbs(qBound(-1024, symbols, 1024));
        cursor.beginEditBlock();
        for (; block.isValid() && block.blockNumber() <= lastBlock; block = block.next()) {
            cursor.setPosition(block.position());
            if (symbols > 0) cursor.insertText(QString(width, u' '));
            else {
                const auto line = block.text();
                int leading = 0;
                while (leading < width && leading < line.size() && line.at(leading).isSpace()) ++leading;
                cursor.setPosition(block.position() + leading, QTextCursor::KeepAnchor);
                cursor.removeSelectedText();
            }
        }
        cursor.endEditBlock();
    }
    void replaceLine(int row, const QString &text) {
        const auto block = document()->findBlockByNumber(row);
        if (isReadOnly() || !block.isValid()) return;
        auto cursor = QTextCursor(block);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        cursor.insertText(text);
    }

    void findText(const QString &needle, const QString &replacement, quint32 packedStart) {
        const int start = cursorAt(unpack(packedStart)).position();
        found = unpack(packedStart);
        if (needle.isEmpty()) return;
        QString pattern = QRegularExpression::escape(needle);
        if (!findSpaces) {
            auto pieces = needle.split(QRegularExpression(QStringLiteral("[ \t]+")));
            for (auto &part : pieces) part = QRegularExpression::escape(part);
            pattern = pieces.join(QStringLiteral("[ \t]+"));
        }
        const QRegularExpression expression(pattern, findCase ? QRegularExpression::NoPatternOption
                                                               : QRegularExpression::CaseInsensitiveOption);
        const QString source = toPlainText();
        QList<QRegularExpressionMatch> matches;
        for (auto it = expression.globalMatch(source, findBack ? 0 : start); it.hasNext();) {
            const auto match = it.next();
            if (findBack && match.capturedEnd() > start) break;
            matches.append(match);
            if (!findBack && !(findReplace && replaceAll)) break;
        }
        if (matches.isEmpty()) return;
        const auto active = findBack ? matches.last() : matches.first();
        QTextCursor cursor(document());
        cursor.setPosition(int(active.capturedStart()));
        found = point(cursor);
        if (findReplace && !isReadOnly()) {
            if (!replaceAll) matches = {active};
            cursor.beginEditBlock();
            for (auto match = matches.crbegin(); match != matches.crend(); ++match) {
                cursor.setPosition(int(match->capturedStart()));
                cursor.setPosition(int(match->capturedEnd()), QTextCursor::KeepAnchor);
                cursor.insertText(replacement);
            }
            cursor.endEditBlock();
            setTextCursor(cursor);
        } else if (selectFound) {
            cursor.setPosition(int(active.capturedEnd()), QTextCursor::KeepAnchor);
            setTextCursor(cursor);
        }
        showCaret();
    }

    void addCompletions(const QString &text, bool notify) {
        static const QRegularExpression words(QStringLiteral("[\\p{L}\\p{N}_~]+"));
        auto entries = completions.stringList();
        QStringList added;
        for (auto matches = words.globalMatch(text); matches.hasNext();) {
            QString word = matches.next().captured();
            if (substituteSpace) word.replace(u'_', u' ');
            if (word.size() < minWordLength || entries.contains(word, Qt::CaseInsensitive)) continue;
            entries.append(word);
            added.append(word);
        }
        entries.sort(Qt::CaseInsensitive);
        completions.setStringList(entries);
        if (notify && addedCompletion) for (const auto &word : added) addedCompletion(word);
    }
    void loadCompletions(const QString &path) {
        if (auto text = readText(path)) { clearCompletions(); addCompletions(*text, true); }
    }
    void saveCompletions(const QString &path) {
        auto entries = completions.stringList();
        if (substituteSpace) for (auto &entry : entries) entry.replace(u' ', u'_');
        writeText(path, entries.join(u'\n'));
    }
    void clearCompletions() { completions.setStringList({}); }
    void hideCompletions() { completer.popup()->hide(); }
    void showCompletions() {
        if (isReadOnly()) return;
        auto cursor = wordCursor(textCursor());
        cursor.setPosition(textCursor().position(), QTextCursor::KeepAnchor);
        const auto prefix = cursor.selectedText();
        if (prefix.size() < minWordLength) { hideCompletions(); return; }
        completer.setCompletionPrefix(prefix);
        if (!completer.completionCount()) { hideCompletions(); return; }
        auto popup = cursorRect();
        popup.setWidth(qMax(1, completionWidth));
        completer.popup()->setMaximumHeight(qMax(1, completionHeight));
        completer.complete(popup);
    }
    int topLine() const { return firstVisibleBlock().blockNumber(); }
    int charWidth() const { return qMax(1, fontMetrics().horizontalAdvance(u'M')); }
    int leftColumn() const { return horizontalScrollBar()->value() / charWidth(); }
    void setLeftColumn(int x) {
        auto *scroll = horizontalScrollBar();
        scroll->setValue(int(qBound(qint64(0), qint64(x) * charWidth(), qint64(scroll->maximum()))));
    }
    int lineHeight() const { return qMax(1, fontMetrics().lineSpacing()); }
    int linesPerPage() const { return viewport()->height() / lineHeight(); }
    qsizetype widestLine(bool visible) const {
        auto block = visible ? firstVisibleBlock() : document()->firstBlock();
        const int end = visible ? block.blockNumber() + linesPerPage() + 1 : blockCount();
        qsizetype width = 0;
        for (; block.isValid() && block.blockNumber() < end; block = block.next())
            width = qMax(width, block.text().size());
        return width;
    }

protected:
    static int mouseButton(Qt::MouseButtons buttons) {
        return buttons.testFlag(Qt::LeftButton) ? 0 : buttons.testFlag(Qt::RightButton) ? 1 :
            buttons.testFlag(Qt::MiddleButton) ? 2 : -1;
    }

    void mousePressEvent(QMouseEvent *event) override {
        mouse = point(cursorForPosition(event->position().toPoint()));
        if (mouseDown) mouseDown(mouseButton(event->button()));
        QPlainTextEdit::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        const auto cursor = cursorForPosition(event->position().toPoint());
        mouse = point(cursor);
        if (mouseMoved) mouseMoved(mouseButton(event->buttons()));
        QPlainTextEdit::mouseMoveEvent(event);
        QList<QTextEdit::ExtraSelection> selections;
        auto link = linkAt(cursor);
        viewport()->setCursor(link.hasSelection() ? Qt::PointingHandCursor : Qt::IBeamCursor);
        if (link.hasSelection()) {
            QTextEdit::ExtraSelection hover;
            hover.cursor = link;
            hover.format.setForeground(linkHoverColor);
            selections.append(hover);
        }
        setExtraSelections(selections);
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        QPlainTextEdit::mouseReleaseEvent(event);
        if (event->button() != Qt::LeftButton || textCursor().hasSelection() || !clickedLink) return;
        const auto link = linkAt(cursorForPosition(event->position().toPoint()));
        if (link.hasSelection()) clickedLink(link.selectedText());
    }
    void paintEvent(QPaintEvent *event) override {
        QPlainTextEdit::paintEvent(event);
        if (!showMargin || marginColumn < 1) return;
        QPainter painter(viewport());
        painter.setPen(marginColor);
        const auto x = document()->documentMargin() + qreal(marginColumn) * charWidth() - horizontalScrollBar()->value();
        painter.drawLine(QLineF(x, 0, x, viewport()->height()));
    }
    void keyPressEvent(QKeyEvent *event) override {
        if (completer.popup()->isVisible() && (event->key() == Qt::Key_Enter || event->key() == Qt::Key_Return ||
            event->key() == Qt::Key_Escape || event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab)) {
            event->ignore();
            return;
        }
        const bool newline = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
        if (newline && !isReadOnly() && (indent > 0 || smartTabs)) {
            auto cursor = textCursor();
            const QString line = cursor.block().text();
            int spaces = 0;
            if (smartTabs) while (spaces < line.size() && line.at(spaces).isSpace()) ++spaces;
            cursor.insertText(u'\n' + line.left(spaces) + QString(qBound(0, indent, 1024), u' '));
            setTextCursor(cursor);
            return;
        }
        QPlainTextEdit::keyPressEvent(event);
        if (completionEnabled && !event->text().isEmpty() && event->text().back().isLetterOrNumber()) showCompletions();
        else if (newline || !event->text().isEmpty()) hideCompletions();
    }

private:
    QTextCursor linkAt(QTextCursor cursor) const {
        const auto block = cursor.block();
        if (!block.layout()) return {};
        const int at = cursor.positionInBlock();
        for (const auto &range : block.layout()->formats()) {
            if (range.format.fontUnderline() && at >= range.start && at < range.start + range.length) {
                cursor.setPosition(block.position() + range.start);
                cursor.setPosition(block.position() + range.start + range.length, QTextCursor::KeepAnchor);
                return cursor;
            }
        }
        return {};
    }
    QStringListModel completions;
    QCompleter completer;
    std::array<QTextCursor, 10> bookmarks;
};
