#include "file_actions.h"
#include "i18n.h"
#include "ui/theme.h"
#include "image_loader.h"
#include <QApplication>
#include <QDialog>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QTemporaryDir>
#include <QTimer>
#include <QThread>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

using namespace v233::viewer;

static int dialogChecks() {
    auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    CHECK(d);
    auto* w = d->findChild<QLineEdit*>("width");
    auto* h = d->findChild<QLineEdit*>("height");
    auto* slider = d->findChild<QSlider*>("scale");
    CHECK(w && h && slider);
    slider->setValue(50);
    CHECK(w->text() == "960" && h->text() == "540");
    w->setText("1000");
    w->textEdited("1000");
    CHECK(h->text() == "563");
    for (const auto& v : QStringList{"1", "10", "100", "1000"}) {
        h->setText(v);
        h->textEdited(v);
    }
    CHECK(w->text() == "1778");
    CHECK(d->findChild<QLabel*>("RowDescWarn")->text().contains("拉伸"));
    bool switched = false;
    for (auto* b : d->findChildren<QPushButton*>()) {
        if (b->text().startsWith("按宽度")) {
            b->click();
            switched = true;
        }
        if (b->text() == "JPG") b->click();
    }
    CHECK(switched && w->text() == "1000" && h->text() == "563");
    if (qEnvironmentVariableIsSet("V233_TEST_SHOTS"))
        d->grab().save("export-test.png");
    return 0;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    struct HideDialogs : QObject {
        bool eventFilter(QObject* object, QEvent* e) override {
            if (e->type() == QEvent::Polish && qobject_cast<QDialog*>(object))
                static_cast<QDialog*>(object)->setAttribute(Qt::WA_DontShowOnScreen);
            return false;
        }
    } hide;
    app.installEventFilter(&hide);
    CHECK(argc == 2);
    v233::i18n::Set(v233::cfg::Lang::ZhHans);
    v233::ui::SetMode(v233::ui::Mode::Dark);
    v233::ui::Apply(app);
    QTemporaryDir dir(QDir::current().filePath("viewer-test-XXXXXX"));
    CHECK(dir.isValid());
    const auto path = dir.filePath("测试图.png");
    const auto target = dir.filePath("out.png");
    const auto jpg = dir.filePath("out.jpg");
    QImage img(1920, 1080, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    img.setPixelColor(0, 0, Qt::red);
    CHECK(img.save(path));
    ExportSource src{path, img, "PNG", 0, 0, stamp(path), {}};
    CHECK(src.original.valid);
    CHECK(proportional(img.size(), 1000, true) == QSize(1000, 563));
    CHECK(proportional(img.size(), 1000, false) == QSize(1778, 1000));
    CHECK(!validSize({0, 1}, src) && !validSize({20000, 20000}, src));
    CHECK(!writeExport(src, {img.size()}, path).isEmpty());
    CHECK(!writeExport(src, {{1080, 1080}}, target).isEmpty());
    CHECK(writeExport(src, {{960, 540}}, target).isEmpty());
    QImage saved(target);
    CHECK(saved.size() == QSize(960, 540) && saved.pixelColor(40, 40).alpha() == 0);
    CHECK(writeExport(src, {{960, 540}, true, 90, false}, jpg).isEmpty());
    CHECK(QImage(jpg).pixelColor(40, 40) == QColor(Qt::white));
    CHECK(writeExport(src, {{960, 540}, true, 90, true}, jpg).isEmpty());
    CHECK(QImage(jpg).pixelColor(40, 40) == QColor(Qt::black));

    int dialogResult = -1;
    QTimer::singleShot(20, [&] {
        dialogResult = dialogChecks();
        if (auto* window = QApplication::activeModalWidget()) window->close();
    });
    CHECK(!exportFile(nullptr, src) && dialogResult == 0);
    QTimer::singleShot(20, [&] {
        if (auto* window = QApplication::activeModalWidget()) {
            if (qEnvironmentVariableIsSet("V233_TEST_SHOTS")) window->grab().save("delete-test.png");
            window->close();
        }
    });
    CHECK(!confirmDelete(nullptr, path, img, true, DeleteMode::Recycle) && QFileInfo::exists(path));

    for (auto mode : {DeleteMode::Recycle, DeleteMode::Permanent}) {
        for (auto key : {Qt::Key_Return, Qt::Key_Enter, Qt::Key_Escape}) {
            QTimer::singleShot(20, [=] {
                if (auto* dialog = QApplication::activeModalWidget()) {
                    QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
                    QApplication::sendEvent(dialog, &event);
                    if (dialog->isVisible()) dialog->close();
                }
            });
            CHECK(confirmDelete(nullptr, path, img, true, mode) == (key != Qt::Key_Escape));
            CHECK(QFileInfo::exists(path));
        }
    }
    const auto disposable = dir.filePath("permanent.png");
    CHECK(img.save(disposable));
    const auto before = stamp(disposable);
    CHECK(!deletePermanently(disposable, {}));
    CHECK(!deletePermanently(disposable, src.original));
    CHECK(stamp(disposable) == before);
    CHECK(deletePermanently(disposable, before));
    CHECK(!QFileInfo::exists(disposable) && QFileInfo::exists(path));

    QWidget owner, second;
    FileSession a, b;
    bool notified = false;
    CHECK(a.claim(&owner, path, [&] { notified = true; }) == FileSession::Result::Claimed);
    CHECK(b.claim(&second, path.toUpper(), [] {}) == FileSession::Result::Existing);
    for (int i = 0; i < 50 && !notified; ++i) {
        QApplication::processEvents();
        QThread::msleep(2);
    }
    CHECK(notified);
    CHECK(a.claim(&owner, target, [] {}) == FileSession::Result::Claimed);
    CHECK(b.claim(&second, path, [] {}) == FileSession::Result::Claimed);
    QFile changed(path);
    CHECK(changed.open(QIODevice::Append));
    changed.write("changed");
    changed.close();
    CHECK(!writeExport(src, {{960, 540}}, target).isEmpty());
    CHECK(!recycle(&owner, path, src.original) && QFileInfo::exists(path));

    const auto svg = dir.filePath("test.svg");
    QFile svgFile(svg);
    CHECK(svgFile.open(QIODevice::WriteOnly));
    svgFile.write(R"(<svg xmlns="http://www.w3.org/2000/svg" width="40" height="20"><rect width="20" height="20" fill="red"/></svg>)");
    svgFile.close();
    ExportSource vector{svg, {}, "SVG", 0, 90, stamp(svg), {}};
    CHECK(writeExport(vector, {{150, 300}}, target).isEmpty());
    CHECK(QImage(target).pixelColor(30, 40) == QColor(Qt::red));
    CHECK(QImage(target).pixelColor(30, 280).alpha() == 0);
    CHECK(!validSize({9000, 10}, vector));
    const auto obj = dir.filePath("triangle.obj");
    QFile mesh(obj);
    CHECK(mesh.open(QIODevice::WriteOnly));
    mesh.write("v -1 -1 0\nv 1 -1 0\nv 0 1 0\nf 1 2 3\n");
    mesh.close();
    v233::scene3d::Scene scene;
    CHECK(v233::scene3d::LoadScene(obj.toStdWString().c_str(), scene, nullptr));
    v233::scene3d::Camera camera;
    v233::scene3d::FrameScene(scene, camera, 1.0f);
    auto render = modelRenderer(scene, camera, v233::scene3d::ShadeMode::Clay);
    ExportSource model{obj, render({64, 64}), "OBJ", 0, 0, stamp(obj), render};
    CHECK(!model.image.isNull());
    CHECK(writeExport(model, {{320, 320}}, target).isEmpty());
    const QImage frame(target);
    CHECK(frame.size() == QSize(320, 320) && frame.pixelColor(160, 160).alpha() > 0);
    CHECK(frame.pixelColor(0, 0).alpha() == 0);

    const QString ai = app.arguments().at(1);
    for (int page : {-1, 0, 2}) {
        QImage original;
        ImageMeta meta;
        QString error;
        CHECK(LoadImageFile(ai, page, original, meta, error, 600));
        ExportSource board{ai, original, "AI", page, 0, stamp(ai), {}};
        CHECK(writeExport(board, {original.size()}, target).isEmpty());
        if (qEnvironmentVariableIsSet("V233_TEST_SHOTS")) {
            original.save(QString("origin%1.png").arg(page));
            QImage(target).save(QString("output%1.png").arg(page));
        }
        CHECK(QImage(target).convertToFormat(QImage::Format_RGB32) ==
              original.convertToFormat(QImage::Format_RGB32));
    }
    return 0;
}
