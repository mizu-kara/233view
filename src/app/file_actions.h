#pragma once
#include "file_session.h"
#include <QImage>
#include "v233/scene3d.h"

namespace v233::viewer {
struct ExportSource {
    QString path;
    QImage image;
    QString format;
    int page = 0;
    int rotation = 0;
    FileStamp original;
    std::function<QImage(QSize)> renderModel;
};
struct ExportOptions {
    QSize size;
    bool jpeg = false;
    int quality = 90;
    bool black = false;
};
// The scene remains owned by the viewer while the modal dialog is active.
std::function<QImage(QSize)> modelRenderer(const scene3d::Scene& scene, scene3d::Camera camera,
                                           scene3d::ShadeMode shade);
QSize proportional(QSize base, int pixels, bool byWidth);
bool validSize(QSize size, const ExportSource& source);
QString writeExport(const ExportSource& source, ExportOptions options, const QString& target);
bool confirmDelete(QWidget* parent, const QString& path, const QImage& preview, bool multi, DeleteMode mode);
bool exportFile(QWidget* parent, const ExportSource& source);
}
