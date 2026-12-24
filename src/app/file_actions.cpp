#include <QRegularExpression>
#include "file_actions.h"
#include "i18n.h"
#include "image_loader.h"
#include "ui/theme.h"

#include <QApplication>
#include <QButtonGroup>
#include <QDialog>
#include <QDir>
#include <QDoubleValidator>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QImageWriter>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

namespace v233::viewer {
using i18n::T;
namespace {

bool pagedVector(const ExportSource& s) {
    return s.format == "AI" || s.format == "PDF";
}

QImage renderVector(const ExportSource& source, int longest) {
    QImage result;
    if (source.format == "SVG") {
        // Preserve the decoder's helper-process boundary, even for upscaling.
        QProcess renderer;
        renderer.start(QCoreApplication::applicationDirPath() + "/233Render.exe",
                       {"--in", source.path, "--out", "-", "--size", QString::number(longest), "--fit"});
        if (!renderer.waitForFinished(15000) || renderer.exitCode() != 0 ||
            !result.loadFromData(renderer.readAllStandardOutput(), "PNG")) return {};
    } else {
        ImageMeta meta;
        QString error;
        if (!LoadImageFile(source.path, source.page, result, meta, error, longest)
            || meta.formatName != source.format || meta.pageIndex != source.page) return {};
    }
    if (source.rotation) result = result.transformed(QTransform().rotate(source.rotation));
    return result;
}

QImage composite(const QImage& image, bool black) {
    QImage out(image.size(), QImage::Format_RGB32);
    if (out.isNull()) return {};
    out.fill(black ? Qt::black : Qt::white);
    QPainter painter(&out);
    painter.drawImage(out.rect(), image);
    return out;
}

void setup(QDialog& dialog, const QString& title) {
    dialog.setObjectName("FileDialog");
    dialog.setWindowTitle(title);
    dialog.setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    dialog.setStyleSheet(ui::SettingsStyleSheet());
    dialog.setWindowModality(Qt::WindowModal);
}

QLabel* label(const QString& text, const char* style = "FieldLabel") {
    auto* l = new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setText(text);
    l->setObjectName(style);
    return l;
}

QPushButton* button(const QString& text, const char* kind = "") {
    auto* b = new QPushButton(text);
    b->setProperty("kind", kind);
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QHBoxLayout* row(QVBoxLayout* layout) {
    auto* r = new QHBoxLayout;
    r->setSpacing(8);
    layout->addLayout(r);
    return r;
}

QLabel* fileTitle(const QString& path, int width) {
    auto* name = label({}, "RowLabel");
    name->setText(name->fontMetrics().elidedText(QFileInfo(path).fileName(), Qt::ElideMiddle, width));
    name->setToolTip(QDir::toNativeSeparators(path).toHtmlEscaped());
    return name;
}

QString dimensions(QSize size) {
    return QStringLiteral("%1 × %2 px").arg(size.width()).arg(size.height());
}

void previewOn(QLabel* view, const QImage& original, bool jpg, bool black) {
    const auto& theme = ui::Current();
    QPixmap result(view->size());
    result.fill(ui::C(theme.bg_sunken));
    QPainter p(&result);
    QImage image = original.scaled(view->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    image.setDevicePixelRatio(1);
    QRect rect(QPoint(), image.size());
    rect.moveCenter(result.rect().center());
    if (jpg) {
        p.fillRect(rect, black ? Qt::black : Qt::white);
    } else {
        p.setClipRect(rect);
        for (int y = 0; y < rect.height(); y += 8)
            for (int x = 0; x < rect.width(); x += 8)
                p.fillRect(rect.x() + x, rect.y() + y, 8, 8,
                    ui::C(((x + y) / 8) % 2 ? theme.canvas_checker_a : theme.canvas_checker_b));
    }
    p.drawImage(rect, image);
    p.end();
    view->setPixmap(result);
}
}

std::function<QImage(QSize)> modelRenderer(const scene3d::Scene& scene, scene3d::Camera camera,
                                           scene3d::ShadeMode shade) {
    return [&scene, camera, shade](QSize size) {
        scene3d::RenderOptions opt;
        opt.width = size.width();
        opt.height = size.height();
        opt.bg_rgba = nullptr;
        opt.shade = shade;
        std::vector<uint8_t> bgra;
        if (!scene3d::Render(scene, camera, opt, bgra, nullptr)) return QImage();
        return QImage(bgra.data(), size.width(), size.height(), QImage::Format_ARGB32).copy();
    };
}

QSize proportional(QSize base, int pixels, bool byWidth) {
    if (base.isEmpty() || pixels < 1) return {};
    const int fixed = byWidth ? base.width() : base.height();
    const int other = byWidth ? base.height() : base.width();
    const qint64 scaled = (qint64(pixels) * other + fixed / 2) / fixed;
    if (scaled > INT_MAX) return {};
    const int rounded = qMax(1, int(scaled));
    return byWidth ? QSize(pixels, rounded) : QSize(rounded, pixels);
}

bool validSize(QSize size, const ExportSource& s) {
    const int limit = (pagedVector(s) || s.format == "SVG" || s.renderModel) ? 8192 : 32768;
    return !size.isEmpty() && qMax(size.width(), size.height()) <= limit &&
           qint64(size.width()) * size.height() <= 64000000;
}

QString writeExport(const ExportSource& s, ExportOptions o, const QString& target) {
    if (!validSize(o.size, s)) return T("FI-limit");
    if (!s.image.isNull() && !pagedVector(s) &&
        proportional(s.image.size(), o.size.width(), true) != o.size &&
        proportional(s.image.size(), o.size.height(), false) != o.size)
        return T("FI-stretch");
    const auto dest = stamp(target);
    if (QFileInfo(target) == QFileInfo(s.path) ||
        (dest.valid && s.original.valid && dest.id == s.original.id && dest.volume == s.original.volume))
        return T("FI-original");
    if (!s.original.valid || stamp(s.path) != s.original) return T("FI-changed");
    QImage img = s.image;
    if (s.renderModel) img = s.renderModel(o.size);
    else if (pagedVector(s) || s.format == "SVG")
        img = renderVector(s, qMax(o.size.width(), o.size.height()));
    if (img.isNull()) return T("FI-render");
    img.setDevicePixelRatio(1);
    if (img.size() != o.size) img = img.scaled(o.size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (o.jpeg && !img.isNull()) img = composite(img, o.black);
    if (img.isNull()) return T("FI-render");
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly)) return file.errorString();
    QImageWriter writer(&file, o.jpeg ? "jpeg" : "png");
    if (o.jpeg) writer.setQuality(o.quality);
    if (!writer.write(img)) return writer.errorString();
    if (!file.commit()) return file.errorString();
    return {};
}

bool confirmDelete(QWidget* parent, const QString& path, const QImage& image, bool multi, DeleteMode mode) {
    const bool permanent = mode == DeleteMode::Permanent;
    QDialog dialog(parent);
    setup(dialog, T(permanent ? "FI-permanent" : "FI-delete"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(16);
    layout->addWidget(label(T(permanent ? "FI-permanentConfirm" : "FI-confirm"), "PageTitle"));
    auto* details = row(layout);
    auto* preview = new QLabel;
    preview->setFixedSize(76, 64);
    previewOn(preview, image, false, false);
    details->addWidget(preview);
    auto* info = new QVBoxLayout;
    info->addWidget(fileTitle(path, 330));
    const auto file = QFileInfo(path);
    auto* location = label({}, "RowDesc");
    location->setText(location->fontMetrics().elidedText(QDir::toNativeSeparators(file.absolutePath()),
                                                         Qt::ElideMiddle, 330));
    location->setToolTip(QDir::toNativeSeparators(path).toHtmlEscaped());
    info->addWidget(location);
    info->addWidget(label(QLocale().formattedDataSize(file.size())));
    details->addLayout(info, 1);
    auto* note = label(T(permanent ? "FI-permanentHint" : multi ? "FI-whole" : "FI-trashHint"),
                       (permanent || multi) ? "RowDescWarn" : "ConfirmBody");
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* actions = row(layout);
    actions->addStretch();
    auto* cancel = button(T("D-cancel"));
    auto* confirm = button(T(permanent ? "FI-permanent" : "FI-trash"), "danger");
    actions->addWidget(cancel);
    actions->addWidget(confirm);
    cancel->setAutoDefault(true);
    confirm->setAutoDefault(true);
    confirm->setDefault(true);
    confirm->setFocus();
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(confirm, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.setMinimumWidth(480);
    return dialog.exec() == QDialog::Accepted;
}

bool exportFile(QWidget* parent, const ExportSource& source) {
    QDialog dialog(parent);
    setup(dialog, T("FI-export"));
    // PDF points and artboard overviews have no intrinsic pixel resolution.
    // Give 100% a fixed reference independent of the viewer's monitor or zoom.
    const bool vector = pagedVector(source) || source.format == "SVG";
    QSize base = source.image.size();
    if (pagedVector(source)) {
        const auto reference = renderVector(source, 2048);
        if (reference.isNull()) {
            QMessageBox::warning(parent, T("FI-export"), T("FI-render"));
            return false;
        }
        base = reference.size();
    }
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(16);
    auto* header = row(layout);
    header->addWidget(label(T("FI-export"), "PageTitle"));
    header->addStretch();
    header->addWidget(fileTitle(source.path, 320));

    auto* body = row(layout);
    body->setSpacing(18);
    auto* card = new QFrame;
    card->setObjectName("Card");
    auto* left = new QVBoxLayout(card);
    left->setContentsMargins(12, 12, 12, 12);
    left->setSpacing(10);
    auto* preview = new QLabel;
    preview->setFixedSize(220, 176);
    left->addWidget(preview);
    left->addWidget(label(T("FI-base"), "RowDesc"));
    left->addWidget(label(dimensions(base), "RowLabel"));
    const bool previewOnly = source.format == "PSD" || source.format == "PSB" || source.format == "EPS";
    const char* hint = previewOnly ? "FI-preview" : source.renderModel ? "FI-model" :
        source.format == "GIF" ? "FI-frame" : vector ? "FI-vector" : "FI-copyHint";
    auto* context = label(T(hint), "RowDesc");
    context->setFixedWidth(220);
    context->setWordWrap(true);
    left->addWidget(context);
    left->addStretch();
    body->addWidget(card);
    auto* right = new QVBoxLayout;
    body->addLayout(right, 1);
    right->setSpacing(10);
    auto* formats = row(right);
    formats->addWidget(label(T("CP-fmt")), 1);
    auto* png = button("PNG");
    auto* jpg = button("JPG");
    auto* group = new QButtonGroup(&dialog);
    for (auto* b : {png, jpg}) {
        b->setCheckable(true);
        group->addButton(b);
        formats->addWidget(b);
    }
    png->setChecked(true);
    auto* scaleRow = row(right);
    scaleRow->addWidget(label(T("FI-scale"), "RowLabel"));
    scaleRow->addStretch();
    auto* percent = new QLineEdit;
    percent->setObjectName("percent");
    auto* validator = new QDoubleValidator(0.001, 100000, 3, percent);
    validator->setNotation(QDoubleValidator::StandardNotation);
    validator->setLocale(QLocale::c());
    percent->setValidator(validator);
    percent->setFixedWidth(86);
    scaleRow->addWidget(percent);
    scaleRow->addWidget(label("%"));
    auto* scale = new QSlider(Qt::Horizontal);
    scale->setRange(1, 400);
    scale->setObjectName("scale");
    right->addWidget(scale);
    auto* presets = row(right);
    auto* dims = row(right);
    auto dimension = [&](const char* key, const char* name) {
        dims->addWidget(label(T(key)));
        auto* value = new QLineEdit;
        value->setObjectName(name);
        value->setValidator(new QIntValidator(1, 32768, value));
        value->setMinimumWidth(72);
        dims->addWidget(value, 1);
        return value;
    };
    auto* w = dimension("FI-width", "width");
    dims->addWidget(label(QStringLiteral("×")));
    auto* h = dimension("FI-height", "height");
    dims->addWidget(label("px"));
    auto* note = label({}, "RowDescWarn");
    note->setMinimumHeight(32);
    note->setWordWrap(true);
    right->addWidget(note);

    auto* choices = row(right);
    auto* useWidth = button(T("FI-byW"));
    auto* useHeight = button(T("FI-byH"));
    choices->addWidget(useWidth);
    choices->addWidget(useHeight);
    auto* qualityRow = row(right);
    auto* qualityTitle = label(T("FI-quality"));
    auto* quality = new QSlider(Qt::Horizontal);
    quality->setRange(1, 100);
    quality->setValue(90);
    auto* qualityValue = label("90");
    qualityValue->setMinimumWidth(28);
    qualityRow->addWidget(qualityTitle);
    qualityRow->addWidget(quality, 1);
    qualityRow->addWidget(qualityValue);
    auto* bg = row(right);
    auto* bgHint = label(T("FI-bg"), "FieldLabel");
    bgHint->setWordWrap(true);
    bg->addWidget(bgHint, 1);
    auto* white = button(T("FI-white"));
    auto* black = button(T("FI-black"));
    white->setStyleSheet("min-width:48px; padding:0 8px;");
    black->setStyleSheet("min-width:48px; padding:0 8px;");
    auto* bgGroup = new QButtonGroup(&dialog);
    for (auto* b : {white, black}) {
        b->setCheckable(true);
        bgGroup->addButton(b);
        bg->addWidget(b);
    }
    white->setChecked(true);
    right->addStretch();
    auto* actions = row(layout);
    auto* result = label({}, "RowLabel");
    actions->addWidget(result, 1);
    auto* cancel = button(T("D-cancel"));
    auto* save = button(T("FI-save"), "primary");
    actions->addWidget(cancel);
    actions->addWidget(save);
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(quality, &QSlider::valueChanged, &dialog,
                     [=](int q) { qualityValue->setText(QString::number(q)); });
    auto refreshPreview = [&] {
        const bool jpeg = jpg->isChecked();
        qualityTitle->setVisible(jpeg);
        quality->setVisible(jpeg);
        qualityValue->setVisible(jpeg);
        const bool alpha = jpeg && source.image.hasAlphaChannel();
        bgHint->setVisible(alpha);
        white->setVisible(alpha);
        black->setVisible(alpha);
        previewOn(preview, source.image, jpeg, black->isChecked());
    };
    QObject::connect(jpg, &QPushButton::toggled, &dialog, refreshPreview);
    QObject::connect(black, &QPushButton::toggled, &dialog, refreshPreview);
    refreshPreview();

    QSize output;
    QSize requested;
    QLineEdit* last = nullptr;
    int priorAxis = 0;
    auto sync = [&](QSize size, QLineEdit* edit, double ratio, bool mismatch) {
        output = size;
        const bool ok = validSize(size, source);
        save->setEnabled(ok);
        if (edit != w) w->setText(size.isEmpty() ? QString() : QString::number(size.width()));
        if (edit != h) h->setText(size.isEmpty() ? QString() : QString::number(size.height()));
        if (edit != percent) percent->setText(QString::number(ratio, 'f', 3)
            .remove(QRegularExpression(QStringLiteral("\\.?0+$"))));
        QSignalBlocker block(scale);
        scale->setValue(qBound(1, qRound(ratio), 400));
        result->setText(ok ? dimensions(size) : QString());
        useWidth->setVisible(mismatch);
        useHeight->setVisible(mismatch);
        if (mismatch) {
            useWidth->setText(T("FI-byW") + " " + QString::number(requested.width()));
            useHeight->setText(T("FI-byH") + " " + QString::number(requested.height()));
        }
        const bool warn = !ok || mismatch || (ratio > 100 && !vector && !source.renderModel);
        note->setStyleSheet(QStringLiteral("color:%1;").arg(ui::C(warn ? ui::Current().state_warn
                                                                     : ui::Current().text_secondary).name()));
        note->setText(!ok ? T("FI-limit") : mismatch ? T("FI-stretch") :
                      ratio > 100 && !vector && !source.renderModel ? T("FI-up") : T("FI-lock"));
    };
    auto byPercent = [&](double value, QLineEdit* edit = nullptr) {
        last = nullptr;
        priorAxis = 0;
        const bool wide = base.width() >= base.height();
        const double pixels = qMax(base.width(), base.height()) * value / 100.;
        QSize size;
        if (pixels > 0 && pixels <= 32768.49)
            size = proportional(base, qMax(1, qRound(pixels)), wide);
        sync(size, edit, value, false);
    };
    auto byAxis = [&](bool width, int value, bool manual) {
        auto* edit = width ? w : h;
        QSize size = proportional(base, value, width);
        if (!manual) priorAxis = 0;
        else if (last && last != edit) priorAxis = width ? output.height() : output.width();
        requested = width ? QSize(value, priorAxis) : QSize(priorAxis, value);
        if (manual && priorAxis && proportional(base, priorAxis, !width) == requested)
            size = requested;  // Rounding the other dimension may differ by a pixel.
        last = manual ? edit : nullptr;
        sync(size, manual ? edit : nullptr, 100. * value / (width ? base.width() : base.height()),
             manual && !size.isEmpty() && priorAxis > 0 && requested != size);
    };
    QObject::connect(w, &QLineEdit::textEdited, &dialog, [&](const QString& v) { byAxis(true, v.toInt(), true); });
    QObject::connect(h, &QLineEdit::textEdited, &dialog, [&](const QString& v) { byAxis(false, v.toInt(), true); });
    QObject::connect(useWidth, &QPushButton::clicked, &dialog, [&] { byAxis(true, requested.width(), false); });
    QObject::connect(useHeight, &QPushButton::clicked, &dialog, [&] { byAxis(false, requested.height(), false); });
    QObject::connect(percent, &QLineEdit::textEdited, &dialog, [&](const QString& v) { byPercent(v.toDouble(), percent); });
    QObject::connect(scale, &QSlider::valueChanged, &dialog, [&](int n) { byPercent(n); });
    for (int n : {25, 50, 100, 200}) {
        auto* preset = button(QString::number(n) + "%");
        preset->setStyleSheet("min-width:42px; padding:0 8px;");
        presets->addWidget(preset, 1);
        QObject::connect(preset, &QPushButton::clicked, &dialog, [&, n] { byPercent(n); });
    }
    byPercent(100);
    QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
        if (!validSize(output, source)) return;
        const QFileInfo original(source.path);
        const bool jpeg = jpg->isChecked();
        const QString ext = jpeg ? ".jpg" : ".png";
        const QString name = original.dir().filePath(original.completeBaseName() + "_" +
            QString::number(output.width()) + "x" + QString::number(output.height()) + ext);
        QString target = QFileDialog::getSaveFileName(&dialog, T("FI-export"), name,
            jpeg ? "JPG (*.jpg *.jpeg)" : "PNG (*.png)");
        if (target.isEmpty()) return;
        if (!target.endsWith(ext, Qt::CaseInsensitive) &&
            !(jpeg && target.endsWith(".jpeg", Qt::CaseInsensitive))) {
            target += ext;
            if (QFileInfo::exists(target)) {
                QMessageBox::warning(&dialog, T("FI-export"), T("FI-original"));
                return;
            }
        }
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const QString error = writeExport(source, {output, jpeg, quality->value(), black->isChecked()}, target);
        QApplication::restoreOverrideCursor();
        if (error.isEmpty()) dialog.accept();
        else QMessageBox::warning(&dialog, T("FI-export"), error);
    });
    dialog.setMinimumSize(674, 430);
    percent->setFocus();
    return dialog.exec() == QDialog::Accepted;
}
}
