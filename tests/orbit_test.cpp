#include "canvas_widget.h"
#include "v233/scene3d.h"

#include <QApplication>
#include <QMouseEvent>
#include <QtMath>
#include <cstdio>

using namespace v233::scene3d;

// Track a triangle on the front of a model, offset from its pivot.
static QPointF marker(float yaw, float pitch) {
    Scene scene;
    auto& mesh = scene.meshes.emplace_back();
    mesh.positions = {-.12f, -.1f, 1, .12f, -.1f, 1, 0, .2f, 1};
    mesh.indices = {0, 1, 2};
    scene.triangle_count = 1;
    scene.bounds.extend({-1, -1, -1});
    scene.bounds.extend({1, 1, 1});
    Camera cam;
    cam.distance = 4;
    cam.yaw = qDegreesToRadians(yaw);
    cam.pitch = qDegreesToRadians(pitch);
    RenderOptions opt;
    opt.width = opt.height = 160;
    std::vector<uint8_t> pixels;
    if (!Render(scene, cam, opt, pixels, nullptr)) return {};
    QPointF sum;
    int count = 0;
    for (uint32_t y = 0; y < opt.height; ++y) {
        for (uint32_t x = 0; x < opt.width; ++x) {
            if (pixels[(y * opt.width + x) * 4 + 3]) {
                sum += QPointF(x, y);
                ++count;
            }
        }
    }
    return count ? sum / count : QPointF{};
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    CanvasWidget canvas;
    canvas.resize(256, 256);
    QImage frame(256, 256, QImage::Format_RGB32);
    frame.fill(Qt::white);
    canvas.setImage(frame);
    canvas.set3DMode(true);
    int calls = 0;
    QPointF angles;
    QObject::connect(&canvas, &CanvasWidget::orbitRequested, [&](float yaw, float pitch) {
        ++calls;
        angles = QPointF(yaw, pitch);
    });
    auto drag = [&](QPointF delta) {
        const QPointF p(128, 128);
        QMouseEvent press(QEvent::MouseButtonPress, p, p, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove, p + delta, p + delta, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, p + delta, p + delta, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&canvas, &press);
        QApplication::sendEvent(&canvas, &move);
        QApplication::sendEvent(&canvas, &release);
        QApplication::sendEvent(&canvas, &move);  // no further rotation after release
    };
    const auto center = marker(0, 0);
    if (center.isNull()) return 1;
    for (QPoint d : {QPoint(30, 0), QPoint(-30, 0), QPoint(0, -30), QPoint(0, 30), QPoint(30, -30)}) {
        calls = 0;
        drag(d);
        auto pos = marker(float(angles.x()), float(angles.y()));
        auto shift = pos - center;
        if (calls != 1 || pos.isNull() || angles != QPointF(-d.x() * .4, d.y() * .4) ||
            (d.x() && shift.x() * d.x() <= 0) || (d.y() && shift.y() * d.y() <= 0)) {
            std::fprintf(stderr, "drag (%d,%d), marker shift (%.2f,%.2f), events %d\n",
                         d.x(), d.y(), shift.x(), shift.y(), calls);
            return 2;
        }
    }
    canvas.set3DMode(false);
    calls = 0;
    drag({20, 20});
    return calls == 0 ? 0 : 3;
}
