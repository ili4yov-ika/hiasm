#include "property_image_editor.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QImageReader>
#include <QLabel>
#include <QMessageBox>
#include <QSaveFile>
#include <QToolButton>
#include <QTransform>
#include <QVBoxLayout>
#include <QtEndian>

namespace {
QString trMain(const char *text) { return QCoreApplication::translate("MainWindow", text); }
constexpr quint32 imageLimit = 4 * 1024 * 1024;
}

bool imageProperty(int type) { return type == 6 || type == 11 || type == 17 || type == 23; }

QImage decodePropertyImage(const QString &value) {
    if (value.size() > 2 * (imageLimit + 65536)) return {};
    if (!value.startsWith("[ZIP") || !value.endsWith(u']'))
        return QImage::fromData(QByteArray::fromBase64(value.toLatin1()));
    auto bytes = QByteArray::fromHex(value.mid(4, value.size() - 5).toLatin1());
    if (bytes.size() < 5) return {};
    const auto length = qFromLittleEndian<quint32>(bytes.constData());
    if (!length || length > imageLimit) return {};
    qToBigEndian(length, bytes.data());
    const auto decoded = qUncompress(bytes);
    return decoded.size() == length ? QImage::fromData(decoded) : QImage();
}

std::optional<QString> encodePropertyImage(const QImage &image, int type) {
    if (image.isNull()) return QString();
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    const auto *format = type == 6 ? "ICO" : type == 11 ? "BMP" : type == 17 ? "JPEG" : "PNG";
    if (!image.save(&buffer, format) || bytes.size() > imageLimit) return std::nullopt;
    if (type == 23) return QString::fromLatin1(bytes.toBase64());
    auto compressed = qCompress(bytes);
    qToLittleEndian(quint32(bytes.size()), compressed.data());
    return QStringLiteral("[ZIP") + QString::fromLatin1(compressed.toHex().toUpper()) + u']';
}

std::optional<QString> editPropertyImage(QWidget *parent, int type, bool icon, const QString &original) {
    QDialog dialog(parent);
    dialog.setObjectName(icon ? "iconEditor" : "pictureEditor");
    dialog.setWindowTitle(icon ? trMain("Icon") : trMain("Picture editor"));
    dialog.resize(icon ? QSize(340, 260) : QSize(560, 400));
    auto *layout = new QVBoxLayout(&dialog);
    auto *tools = new QHBoxLayout;
    layout->addLayout(tools);
    auto *preview = new QLabel(&dialog);
    preview->setObjectName("imagePreview");
    preview->setAlignment(Qt::AlignCenter);
    preview->setBackgroundRole(QPalette::Base);
    preview->setAutoFillBackground(true);
    preview->setMinimumSize(160, 140);
    layout->addWidget(preview, 1);
    auto *size = new QLabel(&dialog);
    layout->addWidget(size);
    QImage image = decodePropertyImage(original);
    bool changed = false;
    const auto refresh = [&] {
        if (image.isNull()) preview->setText(trMain("No image"));
        else preview->setPixmap(QPixmap::fromImage(image.scaled(320, 220, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        size->setText(trMain("Size: %1 × %2").arg(image.width()).arg(image.height()));
    };
    const auto setImage = [&](QImage next) {
        if (!next.isNull() && (next.width() > 1024 || next.height() > 1024)) {
            QMessageBox::warning(&dialog, dialog.windowTitle(), trMain("Maximum image size is 1024 × 1024."));
            return;
        }
        image = std::move(next);
        changed = true;
        refresh();
    };
    const auto tool = [&](const char *id, const QString &caption, auto operation) {
        auto *button = new QToolButton(&dialog);
        button->setObjectName(QString::fromLatin1(id));
        button->setText(caption);
        tools->addWidget(button);
        QObject::connect(button, &QToolButton::clicked, &dialog, operation);
    };
    tool("imageOpen", trMain("Open image"), [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, dialog.windowTitle(), {},
            trMain("Images (*.ico *.png *.bmp *.jpg *.jpeg *.gif *.webp);;All files (*)"));
        if (path.isEmpty()) return;
        QImageReader reader(path);
        reader.setAutoTransform(true);
        const auto dimensions = reader.size();
        if (dimensions.width() > 1024 || dimensions.height() > 1024) {
            QMessageBox::warning(&dialog, dialog.windowTitle(), trMain("Maximum image size is 1024 × 1024."));
            return;
        }
        auto loaded = reader.read();
        if (loaded.isNull()) QMessageBox::warning(&dialog, dialog.windowTitle(), reader.errorString());
        else setImage(std::move(loaded));
    });
    tool("imageClear", trMain("Clear image"), [&] { setImage({}); });
    tool("imagePaste", trMain("Paste image"), [&] {
        auto copied = QApplication::clipboard()->image();
        if (!copied.isNull()) setImage(std::move(copied));
    });
    if (!icon) {
        tool("imageRotate", trMain("Rotate right"), [&] {
            if (!image.isNull()) setImage(image.transformed(QTransform().rotate(90)));
        });
        tool("imageSave", trMain("Save image"), [&] {
            if (image.isNull()) return;
            const auto path = QFileDialog::getSaveFileName(&dialog, trMain("Save image"), {}, trMain("PNG image (*.png)"));
            if (path.isEmpty()) return;
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || !image.save(&file, "PNG") || !file.commit())
                QMessageBox::warning(&dialog, dialog.windowTitle(), trMain("Could not save the image."));
        });
    }
    tools->addStretch();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    if (dialog.exec() != QDialog::Accepted || !changed) return std::nullopt;
    const auto encoded = encodePropertyImage(image, type);
    if (!encoded) QMessageBox::warning(parent, dialog.windowTitle(), trMain("Could not encode the image for this property."));
    return encoded;
}
