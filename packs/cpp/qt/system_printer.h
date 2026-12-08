#pragma once

#include <QFileInfo>
#include <QImage>
#include <QPageSetupDialog>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QScopeGuard>
#include <QTextDocument>
#include <QWidget>
#include <functional>

namespace HiasmSystem {

class Printer final : public QObject {
public:
    using QObject::QObject;
    QString title, file;
    QPrinter device;
    std::function<void()> drawPage;
    QImage *context() { return page_; }

    bool configure(QWidget &parent) {
        QPageSetupDialog dialog(&device, &parent);
        return dialog.exec() == QDialog::Accepted;
    }

    bool print(QWidget &parent, const QString &text, bool rich, bool choose) {
        if (page_) return false;
        device.setDocName(title);
        if (QFileInfo(file).suffix().compare(QStringLiteral("pdf"), Qt::CaseInsensitive) == 0) {
            device.setOutputFormat(QPrinter::PdfFormat);
            device.setOutputFileName(file);
        } else {
            device.setOutputFormat(QPrinter::NativeFormat);
            device.setOutputFileName({});
        }
        if (choose) {
            QPrintDialog dialog(&device, &parent);
            if (dialog.exec() != QDialog::Accepted) return false;
        }
        if (!device.isValid()) return false;
        QTextDocument document;
        if (rich) document.setHtml(text);
        else document.setPlainText(text);
        if (drawPage) {
            const auto paper = device.pageLayout().paintRectPixels(device.resolution()).size();
            if (paper.isEmpty() || qint64(paper.width()) * paper.height() > 64 * 1024 * 1024) return false;
            QImage page(paper, QImage::Format_ARGB32_Premultiplied);
            if (page.isNull()) return false;
            page_ = &page;
            const auto clear = qScopeGuard([&] { page_ = nullptr; });
            QPainter output;
            if (!output.begin(&device)) return false;
            document.setPageSize(paper);
            for (int i = 0, pages = document.pageCount(); i < pages; ++i) {
                if (i && !device.newPage()) return false;
                page.fill(Qt::transparent);
                drawPage();
                const auto top = qreal(i) * paper.height();
                output.save();
                output.translate(0, -top);
                document.drawContents(&output, QRectF(QPointF(0, top), QSizeF(paper)));
                output.restore();
                output.drawImage(QPoint(0, 0), page);
            }
            if (!output.end()) return false;
        } else {
            document.print(&device);
        }
        return device.printerState() != QPrinter::Error && device.printerState() != QPrinter::Aborted;
    }
private:
    QImage *page_ = nullptr;
};

}
