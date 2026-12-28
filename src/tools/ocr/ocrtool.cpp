// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2017-2019 Alejandro Sirgo Rica & Contributors

#include "ocrtool.h"
#include "capturecontext.h"
#include "capturetool.h"
#include <QApplication>
#include <QClipboard>
#include <QDebug>
#include <QPixmap>
#include <QProcess>
#include <QString>
#include <leptonica/allheaders.h>
#include <tesseract/baseapi.h>

OcrTool::OcrTool(QObject* parent)
  : AbstractActionTool(parent)
{}

bool OcrTool::closeOnButtonPressed() const
{
    return true;
}

QIcon OcrTool::icon(const QColor& background, bool inEditor) const
{
    Q_UNUSED(inEditor)
    return QIcon(iconPath(background) + "ocr.svg");
}

QString OcrTool::name() const
{
    return tr("OCR");
}

CaptureTool::Type OcrTool::type() const
{
    return CaptureTool::TYPE_OCR;
}

QString OcrTool::description() const
{
    return tr("Extract text from selection and copy to clipboard");
}

CaptureTool* OcrTool::copy(QObject* parent)
{
    return new OcrTool(parent);
}

void OcrTool::pressed(CaptureContext& context)
{
    emit requestAction(REQ_CLEAR_SELECTION);

    const QPixmap pixmapToProcess = context.selectedScreenshotArea();
    qDebug() << "OCR: Processing image size:"
             << pixmapToProcess.width() << "x"
             << pixmapToProcess.height();

    const QString extractedText = performOCR(pixmapToProcess);

    if (!extractedText.isEmpty()) {
        const bool isWayland =
            !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty() ||
            qEnvironmentVariable("XDG_SESSION_TYPE") == QStringLiteral("wayland");

        const QString clipTool = isWayland
            ? QStringLiteral("wl-copy")
            : QStringLiteral("xclip");

        const QStringList clipArgs = isWayland
            ? QStringList{}
            : QStringList{ QStringLiteral("-selection"),
                           QStringLiteral("clipboard") };

        // Delegate clipboard ownership to an external process.
        // QClipboard::setText() loses X11 selection ownership when
        // CaptureWidget is destroyed in daemon mode (i3/tiling WMs).
        // xclip/wl-copy hold ownership independently of the daemon's
        // event loop and service SelectionRequest events until another
        // app claims the clipboard.
        auto* clipProc = new QProcess();
        QObject::connect(clipProc,
                         QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                         clipProc,
                         &QObject::deleteLater);

        clipProc->start(clipTool, clipArgs);

        if (clipProc->waitForStarted(1000)) {
            clipProc->write(extractedText.toUtf8());
            clipProc->closeWriteChannel();
            qDebug() << "OCR: Text handed to" << clipTool
                     << "for clipboard ownership";
        } else {
            qWarning() << "OCR:" << clipTool
                       << "not found, falling back to QClipboard"
                          " (may silently fail in daemon mode)";
            QApplication::clipboard()->setText(extractedText);
            clipProc->deleteLater();
        }
    } else {
        qDebug() << "OCR: No text found";
    }

    emit requestAction(REQ_CAPTURE_DONE_OK);
    emit requestAction(REQ_CLOSE_GUI);
}

QString OcrTool::performOCR(const QPixmap& pixmap)
{
    QImage image = pixmap.toImage();

    if (image.width() < 300 || image.height() < 100) {
        image = image.scaled(image.width() * 2,
                             image.height() * 2,
                             Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }

    image = image.convertToFormat(QImage::Format_Grayscale8);
    image = image.convertToFormat(QImage::Format_RGB888);

    image.setDotsPerMeterX(2835);
    image.setDotsPerMeterY(2835);

    tesseract::TessBaseAPI api;
    const char* languages = "eng+deu+fra+spa+chi_sim+jpn+ara+hin+rus";

    if (api.Init(nullptr, languages)) {
        if (api.Init(nullptr, "eng")) {
            qDebug() << "OCR: Failed to initialize Tesseract";
            return QString();
        }
        qDebug() << "OCR: Using English only";
    } else {
        qDebug() << "OCR: Using multilingual mode";
    }

    api.SetPageSegMode(tesseract::PSM_AUTO);
    api.SetVariable("debug_file", "/dev/null");
    api.SetImage(
      image.bits(), image.width(), image.height(), 3, image.bytesPerLine());

    char* outText = api.GetUTF8Text();
    QString result = QString::fromUtf8(outText);
    delete[] outText;
    api.End();

    return result.trimmed();
}
