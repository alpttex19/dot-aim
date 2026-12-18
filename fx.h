#pragma once
#include <QtWidgets>
#include <cmath>
#include <vector>

constexpr double kPi = 3.14159265358979323846;
constexpr double kTau = 6.28318530717958647692;

enum ParticleKind { Puff, Feather, Sparkle };

struct Particle {
    QPointF pos, vel;
    double age = 0, life = 1, size = 3, rot = 0, spin = 0;
    ParticleKind kind = Puff;
    QColor color;
};

// Everything a themed skin needs to know about the current frame.
struct Skin {
    double R = 8;
    QColor body;
    bool moving = false, locked = false, firing = false, scoped = false;
    double panic = 0;   // 0 = crosshair far away, 1 = touching the target
    double t = 0;       // animation clock (s)
    double run = 0;     // run-cycle phase (rad)
    double held = 0;    // how long the target has been locked (s)
    double bounce = 1;  // 0 = just bounced, 1 = settled
    double pop = 1;     // spawn pop-in scale (1 = settled)
    double hop = 0;     // taunt hop height (px)
    int facing = 1;     // +1 right, -1 left
    int streak = 0;
    double look = 0;    // -1..1, horizontal direction from target to crosshair
    double swipe = -1;  // cat paw swipe progress 0..1, -1 = idle
};

inline double easeOutBack(double x) {
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    constexpr double c1 = 1.70158, c3 = c1 + 1;
    const double u = x - 1;
    return 1 + c3 * u * u * u + c1 * u * u;
}

inline void drawParticles(QPainter &p, const std::vector<Particle> &ps) {
    for (const auto &q : ps) {
        const double k = qBound(0., q.age / q.life, 1.);
        const double fade = k < .12 ? k / .12 : 1. - (k - .12) / .88;
        p.setOpacity(qBound(0., fade, 1.));
        p.save();
        p.translate(q.pos);
        p.rotate(q.rot * 57.29578);
        if (q.kind == Sparkle) {
            const double r = q.size * (1.9 + .5 * (1. - k));
            const double w = r * .26;
            QPainterPath s;
            s.moveTo(0, -r);
            s.quadTo(w, -w, r, 0);
            s.quadTo(w, w, 0, r);
            s.quadTo(-w, w, -r, 0);
            s.quadTo(-w, -w, 0, -r);
            p.setPen(Qt::NoPen);
            p.setBrush(q.color);
            p.drawPath(s);
        } else if (q.kind == Feather) {
            QPainterPath f;
            f.moveTo(-q.size * 1.55, 0);
            f.quadTo(0, -q.size * .85, q.size * 1.55, 0);
            f.quadTo(0, q.size * .85, -q.size * 1.55, 0);
            p.setPen(QPen(q.color.darker(170), 1.1));
            p.setBrush(q.color);
            p.drawPath(f);
            p.drawLine(QPointF(-q.size * 1.8, 0), QPointF(q.size * 1.8, 0));
        } else {
            const double s = q.size * (0.9 + .9 * k);
            p.setPen(QPen(QColor(0, 0, 0, 70), 1.));
            p.setBrush(q.color);
            p.drawEllipse(QPointF(), s, s);
        }
        p.restore();
    }
    p.setOpacity(1);
}

inline void drawBubble(QPainter &p, QRectF box, const QString &text) {
    if (text.isEmpty()) return;
    p.save();
    QPainterPath path;
    path.addRoundedRect(box, 7, 7);
    QPolygonF tail;
    const double cx = box.center().x();
    tail << QPointF(cx - 5, box.bottom() - 1) << QPointF(cx - 1, box.bottom() + 5)
         << QPointF(cx + 3, box.bottom() - 1);
    path.addPolygon(tail);
    path = path.simplified();
    p.setPen(QPen(QColor(40, 40, 50, 220), 1.4));
    p.setBrush(QColor(255, 255, 255, 238));
    p.drawPath(path);
    p.setPen(QColor(45, 40, 55));
    QFont f = p.font();
    f.setBold(true);
    f.setPixelSize(11);
    p.setFont(f);
    p.drawText(box, Qt::AlignCenter, text);
    p.restore();
}

inline void drawChick(QPainter &p, QPointF c, const Skin &s) {
    const double R = s.R;
    const bool detail = R >= 4.5;
    const double tremble = s.locked ? std::sin(s.t * 68.) * R * .07
                                    : s.panic * std::sin(s.t * 42.) * R * .03;
    p.save();
    p.translate(c + QPointF(tremble, -s.hop));
    const double sq = .22 * (1. - qBound(0., s.bounce, 1.));
    p.scale(s.pop * (1. + sq), s.pop * (1. - sq));
    const QColor orange("#ff9f1c"), ink(36, 22, 15);
    if (detail) {
        const double swing = s.moving ? std::sin(s.run) * R * .42 : 0;
        const double lift = s.moving ? qMax(0., std::cos(s.run)) * R * .16 : 0;
        p.setPen(QPen(orange, qMax(1.4, R * .13), Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(-R * .18 + swing, R * .86), QPointF(-R * .18 + swing * 1.15, R * 1.28 - lift));
        p.drawLine(QPointF(R * .18 - swing, R * .86), QPointF(R * .18 - swing * 1.15, R * 1.28 - lift));
        p.drawLine(QPointF(-R * .18 + swing * 1.15, R * 1.28 - lift), QPointF(-R * .04 + swing * 1.15, R * 1.28 - lift));
        p.drawLine(QPointF(R * .18 - swing * 1.15, R * 1.28 - lift), QPointF(R * .32 - swing * 1.15, R * 1.28 - lift));
    }
    p.save();
    if (s.facing < 0) p.scale(-1, 1);
    if (detail) {
        // tail feathers
        QPainterPath tail;
        tail.moveTo(-R * .78, -R * .12);
        tail.quadTo(-R * 1.38, -R * .5, -R * 1.42, -R * .05);
        tail.quadTo(-R * 1.3, R * .22, -R * .78, R * .16);
        tail.closeSubpath();
        p.setPen(QPen(QColor(0, 0, 0, 150), 1.2));
        p.setBrush(s.body.darker(112));
        p.drawPath(tail);
    }
    // body
    p.setPen(QPen(QColor(0, 0, 0, 185), 1.5));
    p.setBrush(s.body);
    p.drawEllipse(QPointF(0, 0), R, R);
    if (detail) {
        // wing
        const double flap = s.locked ? std::sin(s.t * 40.) * 55.
                                     : (s.moving ? std::sin(s.run) * 10. : std::sin(s.t * 2.5) * 4.);
        p.save();
        p.translate(-R * .12, R * .18);
        p.rotate(-18. + flap);
        p.setPen(QPen(QColor(0, 0, 0, 140), 1.2));
        p.setBrush(s.body.darker(116));
        p.drawEllipse(QPointF(-R * .1, 0), R * .5, R * .29);
        p.restore();
        // beak
        QPainterPath beak;
        beak.moveTo(R * .86, -R * .11);
        beak.quadTo(R * 1.12, -R * .02, R * 1.3, R * .08);
        beak.quadTo(R * 1.1, R * .14, R * .87, R * .2);
        beak.closeSubpath();
        p.setPen(QPen(QColor(0, 0, 0, 150), 1.1));
        p.setBrush(orange);
        p.drawPath(beak);
        // eyes
        const double ey = R * .34, ex = R * .38;
        if (s.locked) {
            p.setPen(QPen(ink, qMax(1.3, R * .11), Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            for (double side : {-1., 1.}) {
                const QPointF e(ex + R * .05, side * ey);
                p.drawLine(e + QPointF(-R * .11, side * R * .08), e + QPointF(R * .07, 0));
                p.drawLine(e + QPointF(R * .07, 0), e + QPointF(-R * .11, -side * R * .08));
            }
        } else {
            const double er = R * (.13 + .05 * s.panic + .012 * qMin(s.streak, 10));
            p.setPen(Qt::NoPen);
            p.setBrush(ink);
            for (double side : {-1., 1.}) p.drawEllipse(QPointF(ex, side * ey), er, er);
            p.setBrush(Qt::white);
            for (double side : {-1., 1.}) p.drawEllipse(QPointF(ex + er * .32, side * ey - er * .32), er * .36, er * .36);
        }
        if (R >= 9) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 120, 140, 90));
            p.drawEllipse(QPointF(R * .42, R * .56), R * .14, R * .09);
        }
    }
    p.restore(); // facing
    if (detail && s.panic > .5 && !s.locked) {
        const double a = (s.panic - .5) * 2.;
        p.setOpacity(a * .9);
        p.setPen(QPen(QColor(70, 140, 200), 1.1));
        p.setBrush(QColor("#9fdcff"));
        const QPointF q(R * .52, -R * (.98 - .12 * std::sin(s.t * 7.)));
        QPainterPath d;
        d.moveTo(q.x(), q.y() - R * .26);
        d.quadTo(q.x() + R * .17, q.y() - R * .02, q.x(), q.y() + R * .14);
        d.quadTo(q.x() - R * .17, q.y() - R * .02, q.x(), q.y() - R * .26);
        p.drawPath(d);
        p.setOpacity(1);
    }
    // core: keeps the hitbox-centre pixel exactly the target colour
    p.setPen(Qt::NoPen);
    p.setBrush(s.body);
    const double core = qMin(R, 2.2);
    p.drawEllipse(QPointF(), core, core);
    p.restore();
}

inline void drawSheep(QPainter &p, QPointF c, const Skin &s) {
    const double R = s.R;
    const bool detail = R >= 4.5;
    const double tremble = s.locked ? std::sin(s.t * 62.) * R * .06
                                    : s.panic * std::sin(s.t * 36.) * R * .025;
    p.save();
    p.translate(c + QPointF(tremble, -s.hop));
    const double sq = .2 * (1. - qBound(0., s.bounce, 1.));
    const double crouch = 1. - .06 * s.panic;
    p.scale(s.pop * (1. + sq) * crouch, s.pop * (1. - sq) * crouch);
    if (s.facing < 0) p.scale(-1, 1);
    const QColor ink(40, 44, 54);
    if (detail) {
        // legs
        const double sw = s.moving ? std::sin(s.run) * R * .3 : 0;
        const double fl = s.locked ? std::sin(s.t * 36.) * R * .12 : 0;
        const double xs[] = {-R * .52, -R * .22, R * .2, R * .5};
        const double dir[] = {1., -1., -1., 1.};
        p.setPen(QPen(ink, qMax(1.6, R * .15), Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 4; i++) {
            const double dx = dir[i] * (sw + fl);
            p.drawLine(QPointF(xs[i] + dx * .4, R * .62), QPointF(xs[i] + dx, R * 1.12));
        }
    }
    // wool puffs (scalloped silhouette, stays inside the hit circle)
    const QColor wool = s.locked ? s.body : s.body.lighter(112);
    QPainterPath cloud;
    cloud.setFillRule(Qt::WindingFill);
    cloud.addEllipse(QPointF(0, 0), R * .82, R * .82);
    for (int i = 0; i < 8; i++) {
        const double a = i * 0.785398 + .39;
        cloud.addEllipse(QPointF(std::cos(a) * R * .66, std::sin(a) * R * .66), R * .34, R * .34);
    }
    cloud = cloud.simplified();
    p.setPen(QPen(QColor(0, 0, 0, 185), 1.5));
    p.setBrush(wool);
    p.drawPath(cloud);
    if (detail) {
        // wool curls
        p.setPen(QPen(s.body.darker(112), qMax(1., R * .07), Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        for (int i = 0; i < 5; i++) {
            const double a = i * 1.2566 + .3;
            p.drawArc(QRectF(std::cos(a) * R * .46 - R * .16, std::sin(a) * R * .46 - R * .16, R * .32, R * .32), 20 * 16, 220 * 16);
        }
        // ear
        p.setPen(QPen(QColor(0, 0, 0, 170), 1.2));
        p.setBrush(ink);
        p.save();
        p.translate(-R * .08, -R * .08);
        p.rotate((s.panic > .4 || s.locked ? -28. : -8.) + (s.locked ? std::sin(s.t * 30.) * 12. : 0.));
        p.drawEllipse(QPointF(-R * .82, 0), R * .24, R * .1);
        p.restore();
        // face
        p.setPen(QPen(QColor(0, 0, 0, 170), 1.2));
        p.setBrush(ink);
        p.drawEllipse(QPointF(R * .5, 0), R * .4, R * .34);
        // forehead wool
        p.setPen(Qt::NoPen);
        p.setBrush(wool);
        p.drawEllipse(QPointF(R * .3, -R * .22), R * .18, R * .15);
        p.drawEllipse(QPointF(R * .36, -R * .02), R * .16, R * .14);
        // eyes
        for (double side : {-1., 1.}) {
            const QPointF e(R * .56, side * R * .11);
            if (s.locked) {
                p.setPen(QPen(Qt::white, qMax(1.2, R * .09), Qt::SolidLine, Qt::RoundCap));
                p.setBrush(Qt::NoBrush);
                p.drawLine(e + QPointF(-R * .07, side * R * .055), e + QPointF(R * .055, 0));
                p.drawLine(e + QPointF(R * .055, 0), e + QPointF(-R * .07, -side * R * .055));
            } else {
                p.setPen(Qt::NoPen);
                p.setBrush(Qt::white);
                p.drawEllipse(e, R * .09, R * .09);
                p.setBrush(ink);
                p.drawEllipse(e + QPointF(s.look * R * .04, 0), R * .048, R * .048);
            }
        }
    }
    // core
    p.setPen(Qt::NoPen);
    p.setBrush(s.body);
    p.drawEllipse(QPointF(), qMin(R * .5, 2.0), qMin(R * .5, 2.0));
    p.restore();
}

inline void drawButterfly(QPainter &p, QPointF c, const Skin &s) {
    const double R = s.R;
    const bool detail = R >= 4.5;
    p.save();
    p.translate(c + QPointF(0, -s.hop));
    p.scale(s.pop, s.pop);
    const double sway = std::sin(s.t * 4.6) * 7. + (s.locked ? std::sin(s.t * 46.) * 4. : 0.)
                        - s.look * 12. * s.panic;
    p.rotate(sway);
    const QColor ink(30, 26, 40);
    // wing base = hit circle
    p.setPen(QPen(QColor(0, 0, 0, 185), 1.5));
    p.setBrush(s.body);
    p.drawEllipse(QPointF(0, 0), R, R);
    // four wing lobes with markings
    for (int i = 0; i < 4; i++) {
        const double sx = (i % 2) == 0 ? -1. : 1.;
        const bool upper = i < 2;
        const double cx = sx * R * (upper ? .42 : .36);
        const double cy = upper ? -R * .34 : R * .36;
        const double rx = R * (upper ? .38 : .30), ry = R * (upper ? .52 : .40);
        const double dir = upper ? -1. : 1.;
        p.save();
        p.translate(cx, cy);
        p.rotate(sx * (upper ? 25. : -25.));
        p.setPen(QPen(QColor(0, 0, 0, 175), 1.4));
        p.setBrush(upper ? s.body : s.body.darker(110));
        p.drawEllipse(QPointF(), rx, ry);
        if (detail) {
            p.setPen(QPen(s.body.darker(140), qMax(1., R * .07), Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(0, -dir * ry * .25), QPointF(0, dir * ry * .8));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 200));
            p.drawEllipse(QPointF(0, dir * ry * .42), R * (upper ? .12 : .09), R * (upper ? .14 : .1));
        }
        if (detail && s.locked) {
            const int a = int(80 + 60 * std::sin(s.t * 22. + i));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, qBound(10, a, 150)));
            p.drawEllipse(QPointF(), rx * .55, ry * .55);
        }
        p.restore();
    }
    // antennae
    if (detail) {
        p.setPen(QPen(QColor(0, 0, 0, 170), qMax(1.2, R * .09), Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        for (double side : {-1., 1.}) {
            QPainterPath a;
            a.moveTo(side * R * .08, -R * .85);
            a.quadTo(side * R * .22, -R * 1.28, side * R * .5, -R * 1.36);
            p.drawPath(a);
            p.setBrush(s.body.darker(110));
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(side * R * .52, -R * 1.37), R * .09, R * .09);
        }
    }
    // body: head + two segments, leaving the centre clear
    p.setPen(QPen(ink, qMax(1.6, R * .12), Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(0, -R * .8), QPointF(0, -R * .22));
    p.drawLine(QPointF(0, R * .22), QPointF(0, R * .72));
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    p.drawEllipse(QPointF(0, -R * .84), R * .16, R * .14);
    // core
    p.setBrush(s.body);
    p.drawEllipse(QPointF(), qMin(R, 2.0), qMin(R, 2.0));
    p.restore();
}

inline void drawEarShape(QPainter &p, QPointF a, QPointF b, QPointF tip, QPointF c1, QPointF c2,
                          double side, double wag, QColor fill, QColor inner, double innerScale) {
    QPainterPath ear;
    ear.moveTo(a);
    ear.quadTo(c1, tip);
    ear.quadTo(c2, b);
    ear.closeSubpath();
    const QPointF pivot = (a + b) / 2.;
    p.save();
    p.translate(pivot);
    p.rotate(side * wag);
    p.translate(-pivot);
    p.setPen(QPen(QColor(0, 0, 0, 205), 1.5));
    p.setBrush(fill);
    p.drawPath(ear);
    const QPointF mid = (a + b + tip) / 3.;
    p.translate(mid);
    p.scale(innerScale, innerScale);
    p.translate(-mid);
    p.setPen(Qt::NoPen);
    p.setBrush(inner);
    p.drawPath(ear);
    p.restore();
}

// Face parts below are authored at head radius 15 and scaled down to fit the crosshair.
inline void drawFaceNose(QPainter &p, double w, QColor ink) {
    QPainterPath n;
    n.moveTo(-w, -w * .42);
    n.quadTo(0, -w * .85, w, -w * .42);
    n.quadTo(w, w * .35, 0, w * .62);
    n.quadTo(-w, w * .35, -w, -w * .42);
    n.closeSubpath();
    p.setPen(QPen(QColor(20, 12, 8, 220), 1.4));
    p.setBrush(ink);
    p.drawPath(n);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 120));
    p.drawEllipse(QPointF(-w * .32, -w * .38), w * .24, w * .14);
}

inline void drawFaceEyes(QPainter &p, const Skin &s, QColor ink, QColor iris, double ey, double ex) {
    const bool alert = s.locked || s.firing || s.panic > .5;
    for (double side : {-1., 1.}) {
        const QPointF e(side * ex, ey);
        if (s.locked || s.firing) {
            // focused: narrowed eyes looking at the target, slanted brows
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawEllipse(e, 2.9, 2.3);
            p.setBrush(iris);
            p.drawEllipse(e + QPointF(-s.look * 1.8, .2), 1.7, 1.7);
            p.setBrush(ink);
            p.drawEllipse(e + QPointF(-s.look * 1.8, .2), .85, .85);
            p.setPen(QPen(ink, 2.2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(side * (ex + 4.2), ey - 6.2), QPointF(side * (ex - 2.4), ey - 3.2));
        } else if (alert) {
            // alert: wide-eyed, brows raised, pupil follows the target
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawEllipse(e, 3.4, 3.4);
            p.setBrush(iris);
            p.drawEllipse(e + QPointF(-s.look * 1.8, .3), 2.0, 2.0);
            p.setBrush(ink);
            p.drawEllipse(e + QPointF(-s.look * 1.8, .3), 1.0, 1.0);
            p.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(side * (ex + 3.4), ey - 6.4), QPointF(side * (ex - 2.0), ey - 5.6));
        } else {
            p.setPen(Qt::NoPen);
            p.setBrush(ink);
            p.drawEllipse(e, 2.5, 2.7);
            p.setBrush(Qt::white);
            p.drawEllipse(e + QPointF(-.8, -.9), .85, .85);
        }
    }
}

inline void drawFaceMouth(QPainter &p, const Skin &s, QColor ink, QColor tongue) {
    if (s.locked || s.firing || s.scoped) {
        const double bounce = .8 * std::sin(s.t * 24.);
        p.setPen(QPen(QColor(60, 20, 30, 200), 1.2));
        p.setBrush(tongue);
        p.drawRoundedRect(QRectF(-3.0, 7.5, 6.0, 7.5 + bounce), 3.0, 3.0);
        p.setPen(QPen(QColor(20, 12, 8, 220), 1.3));
        p.setBrush(QColor("#4a1d22"));
        p.drawEllipse(QPointF(0, 8.2), 5.2, 3.4);
    } else {
        p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(0, 3.2), QPointF(0, 6.0));
        p.drawArc(QRectF(-6.4, 3.6, 6.4, 5.0), 180 * 16, 180 * 16);
        p.drawArc(QRectF(0, 3.6, 6.4, 5.0), 0, 180 * 16);
    }
}

inline void drawDogEar(QPainter &p, double side, double droop, double wag) {
    const QPointF a(side * 7.5, -13.0), b(side * 12.0, -5.5);
    const QPointF tip = QPointF(side * 16.5, -25.0) * (1. - droop) + QPointF(side * 20.5, 6.5) * droop;
    const QPointF c1 = QPointF(side * 11.0, -20.0) * (1. - droop) + QPointF(side * 20.0, -10.0) * droop;
    const QPointF c2 = QPointF(side * 17.0, -18.0) * (1. - droop) + QPointF(side * 23.0, 4.0) * droop;
    drawEarShape(p, a, b, tip, c1, c2, side, wag,
                 QColor("#c9792f"), QColor(255, 168, 182, 225), .55);
}

inline void drawCollieEar(QPainter &p, double side, double fold, double wag, QColor fill, QColor inner) {
    const QPointF a(side * 7.5, -13.0), b(side * 12.0, -5.5);
    const QPointF tip = QPointF(side * 16.5, -25.5) * (1. - fold) + QPointF(side * 20.0, 4.5) * fold;
    const QPointF c1 = QPointF(side * 11.0, -20.5) * (1. - fold) + QPointF(side * 19.5, -10.0) * fold;
    const QPointF c2 = QPointF(side * 16.5, -18.5) * (1. - fold) + QPointF(side * 22.5, 3.0) * fold;
    drawEarShape(p, a, b, tip, c1, c2, side, wag, fill, inner, .5);
}

inline void drawCollar(QPainter &p, QColor band) {
    p.setPen(QPen(QColor(0, 0, 0, 200), 1.4));
    p.setBrush(band);
    p.drawRoundedRect(QRectF(-10, 11.5, 20, 5.2), 2.4, 2.4);
    p.setBrush(QColor("#ffd34d"));
    p.drawEllipse(QPointF(0, 18.2), 2.6, 2.6);
}

inline void drawDogAim(QPainter &p, const Skin &s) {
    const bool alert = s.locked || s.firing || s.panic > .5;
    const double droop = alert ? 0. : 1.;
    const double wag = s.locked ? std::sin(s.t * 22.) * 8.
                                : (alert ? std::sin(s.t * 9.) * 3. : std::sin(s.t * 2.) * 1.5);
    const QColor fur("#d18a3c"), cream("#f7e3c6"), ink(36, 22, 14), tongue("#ff7b93"), iris("#5a3418");
    p.save();
    p.scale(.74, .74);
    drawDogEar(p, -1., droop, wag);
    drawDogEar(p, 1., droop, wag);
    // head
    p.setPen(QPen(QColor(0, 0, 0, 200), 1.6));
    p.setBrush(fur);
    p.drawEllipse(QPointF(0, -1), 15, 15);
    // forehead tuft
    p.setPen(Qt::NoPen);
    p.setBrush(fur.lighter(115));
    p.drawEllipse(QPointF(0, -12), 4.6, 3.2);
    drawCollar(p, QColor("#e2453c"));
    // muzzle
    p.setPen(QPen(QColor(0, 0, 0, 190), 1.4));
    p.setBrush(cream);
    p.drawEllipse(QPointF(0, 4.2), 11.2, 8.4);
    drawFaceEyes(p, s, ink, iris, -8.2, 6.9);
    drawFaceMouth(p, s, ink, tongue);
    drawFaceNose(p, 4.6, QColor("#35211a"));
    p.restore();
}

inline void drawCollieAim(QPainter &p, const Skin &s) {
    const bool alert = s.locked || s.firing || s.panic > .5;
    const double wag = s.locked ? std::sin(s.t * 24.) * 7. : (alert ? std::sin(s.t * 10.) * 2.5 : std::sin(s.t * 2.) * 1.2);
    const QColor fur("#a8683a"), furDark("#5d3b22"), cream("#fbf4e8"), ink(34, 22, 14),
                 tongue("#ff7b93"), iris("#e0a33c");
    p.save();
    p.scale(.74, .74);
    drawCollieEar(p, -1., 0., wag, furDark, QColor(230, 205, 180, 220));
    drawCollieEar(p, 1., alert ? 0. : 1., -wag, furDark, QColor(230, 205, 180, 220));
    // head
    p.setPen(QPen(QColor(0, 0, 0, 200), 1.6));
    p.setBrush(fur);
    p.drawEllipse(QPointF(0, -1), 15, 15);
    drawCollar(p, QColor("#3f6fd8"));
    // white blaze down the forehead
    p.setPen(Qt::NoPen);
    p.setBrush(cream);
    QPainterPath blaze;
    blaze.moveTo(0, -15.2);
    blaze.quadTo(4.8, -10, 5.4, -2.5);
    blaze.quadTo(-5.4, -2.5, -4.8, -10);
    blaze.closeSubpath();
    p.drawPath(blaze);
    // muzzle
    p.setPen(QPen(QColor(0, 0, 0, 190), 1.4));
    p.setBrush(cream);
    p.drawEllipse(QPointF(0, 4.5), 11.0, 8.6);
    drawFaceEyes(p, s, ink, iris, -8.0, 6.9);
    drawFaceMouth(p, s, ink, tongue);
    drawFaceNose(p, 4.7, QColor("#2c1c15"));
    p.restore();
}

inline void drawPawAim(QPainter &p, const Skin &s) {
    const bool press = s.locked || s.firing;
    const double R0 = s.scoped ? 12.5 : 9.5;
    const QColor bean("#ff8fae"), ink(70, 24, 40);
    double punch = 0.;
    if (s.swipe >= 0.) punch = std::sin(kPi * qBound(0., s.swipe * 1.15, 1.));
    p.save();
    p.translate(-s.look * 4. * punch, 0.);      // lunge toward the target
    const double grow = 1. + .34 * punch;
    p.scale(grow, grow);
    if (press) {
        for (int i = 0; i < 4; i++) {
            const double a = (45. + 90. * i) * kPi / 180.;
            const QPointF u(std::cos(a), std::sin(a));
            const double jitter = s.locked ? std::sin(s.t * 30. + i * 1.3) * .6 : 0.;
            const QPointF r0 = u * (R0 + 3.4), r1 = u * (R0 + 7.4 + jitter);
            p.setPen(QPen(QColor(0, 0, 0, 190), 3.0, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(r0, r1);
            p.setPen(QPen(QColor(255, 255, 255, 240), 1.4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(r0, r1);
        }
    }
    p.save();
    p.translate(0, 1.5);
    QPainterPath pad;
    pad.moveTo(0, -4.4);
    pad.cubicTo(3.6, -4.4, 4.8, -1.2, 4.4, 1.6);
    pad.cubicTo(4.1, 3.8, 1.6, 4.6, 0, 3.6);
    pad.cubicTo(-1.6, 4.6, -4.1, 3.8, -4.4, 1.6);
    pad.cubicTo(-4.8, -1.2, -3.6, -4.4, 0, -4.4);
    p.setPen(QPen(ink, 1.3));
    p.setBrush(bean);
    p.drawPath(pad);
    p.restore();
    for (int i = 0; i < 4; i++) {
        const double deg = 45. + 90. * i;
        const QPointF u(std::cos(deg * kPi / 180.), std::sin(deg * kPi / 180.));
        p.save();
        p.translate(u * R0);
        p.rotate(deg + 90.);
        p.setPen(QPen(ink, 1.3));
        p.setBrush(bean);
        p.drawEllipse(QPointF(), 2.4, 3.3);
        p.restore();
    }
    p.restore();
}

inline void drawTag(QPainter &p, QRectF box, const QString &text, QColor fill, QColor ink, double scale = 1.) {
    if (text.isEmpty()) return;
    p.save();
    p.translate(box.center());
    p.scale(scale, scale);
    p.translate(-box.center());
    p.setPen(QPen(QColor(30, 20, 30, 220), 1.6));
    p.setBrush(fill);
    p.drawRoundedRect(box, box.height() / 2., box.height() / 2.);
    p.setPen(ink);
    QFont f = p.font();
    f.setBold(true);
    f.setPixelSize(12);
    p.setFont(f);
    p.drawText(box, Qt::AlignCenter, text);
    p.restore();
}

// Lock cue drawn around the target: the cursor sits on top of the target
// while locked, so everything here lives on rings just outside the skin.
inline void drawLockLink(QPainter &p, QPointF aim, QPointF dot, double R, int theme, QColor c, double t) {
    const double dist = QLineF(aim, dot).length();
    const QPointF toAim = dist > 1. ? (aim - dot) / dist : QPointF(1, 0);
    const double deg = std::atan2(toAim.y(), toAim.x()) * 57.29578;
    const auto rad = [](double d) { return d * kPi / 180.; };
    p.save();
    p.translate(dot);
    p.setBrush(Qt::NoBrush);
    switch (theme) {
    case ChickDog: {
        // jaws snapping shut on the chick, fangs pointing inward
        const double r = R + 4.5 + .8 * std::sin(t * 20.);
        const double half = 34. + 16. * (std::sin(t * 20.) * .5 + .5);
        for (int pass = 0; pass < 2; pass++) {
            p.setPen(QPen(pass ? c : QColor(0, 0, 0, 200), pass ? 2.2 : 4.6, Qt::SolidLine, Qt::RoundCap));
            for (double centre : {deg, deg + 180.}) {
                p.drawArc(QRectF(-r, -r, 2 * r, 2 * r), int((centre - half) * 16.), int(2 * half * 16.));
                for (double sgn : {-1., 1.}) {
                    const double a = rad(centre + sgn * half);
                    const QPointF tip(std::cos(a) * (r - 4.2), std::sin(a) * (r - 4.2));
                    const QPointF base = tip + (sgn > 0 ? QPointF(-std::sin(a), std::cos(a)) : QPointF(std::sin(a), -std::cos(a))) * (sgn * 3.2);
                    p.drawLine(tip, base);
                }
            }
        }
        break;
    }
    case Sheepdog: {
        // spinning lasso rope: solid ring with twisted ticks and a knot
        const double r = R + 8.;
        const double rot = t * 120.;
        p.setPen(QPen(QColor(0, 0, 0, 200), 4.2, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(QPointF(), r, r);
        p.setPen(QPen(c, 2.2, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(QPointF(), r, r);
        p.setPen(QPen(c.darker(150), 1.3, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 14; i++) {
            p.save();
            p.rotate(rot + i * 360. / 14.);
            p.drawLine(QPointF(r - 1.4, -1.6), QPointF(r + 1.4, 1.6));
            p.restore();
        }
        p.save();
        p.rotate(rot);
        p.setPen(QPen(QColor(0, 0, 0, 200), 1.2));
        p.setBrush(c.lighter(125));
        p.drawEllipse(QPointF(r, 0), 2.9, 2.9);
        p.restore();
        break;
    }
    case CatButterfly: {
        // clamps hugging the butterfly from both sides of the paw
        const double r = R + 8.5 + .8 * std::sin(t * 16.);
        for (int pass = 0; pass < 2; pass++) {
            p.setPen(QPen(pass ? c : QColor(0, 0, 0, 190), pass ? 2.2 : 4.2, Qt::SolidLine, Qt::RoundCap));
            for (double centre : {deg + 90., deg - 90.}) {
                p.drawArc(QRectF(-r, -r, 2 * r, 2 * r), int((centre - 34.) * 16.), int(68. * 16.));
            }
        }
        break;
    }
    default: break;
    }
    p.restore();
}

// Three claw scratch lines sweeping across the cursor after a paw swipe.
inline void drawSwipeMarks(QPainter &p, double k) {
    const double fade = qBound(0., k * 8., 1.) * qBound(0., 1. - k, 1.);
    if (fade <= 0.) return;
    const double deg = -58. + 42. * k;
    const double shift = -7. + 16. * k;
    p.save();
    p.rotate(deg);
    p.setBrush(Qt::NoBrush);
    for (int i = -1; i <= 1; i++) {
        const double off = i * 6.5;
        QPainterPath c;
        c.moveTo(shift - 11., off);
        c.quadTo(shift - 2., off - 2.2 * i, shift + 11., off + 1.6 * i);
        p.setPen(QPen(QColor(0, 0, 0, int(110 * fade)), 4.2, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(c);
        p.setPen(QPen(QColor(255, 236, 242, int(235 * fade)), 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(c);
    }
    p.restore();
}

// Small illustration for the pause dialog: how the round went.
inline QPixmap roundBadge(int theme, double points, bool played) {
    QPixmap pm(112, 76);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const int tier = !played ? 0 : points >= 90 ? 3 : points >= 60 ? 2 : 1;
    const QColor gold("#ffd34d");
    if (theme == 0) {
        const QPointF dc(30, 42);
        // bullseye when great, near the centre when good, way off when poor, neutral when unplayed
        const QPointF ac = tier == 3 ? dc : tier == 2 ? QPointF(35, 41) : tier == 1 ? QPointF(90, 24) : QPointF(76, 36);
        if (tier == 3) {
            p.setPen(QPen(QColor("#55ff92"), 2.0));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(dc, 16, 16);
        }
        p.setPen(QPen(QColor(0, 0, 0, 185), 1.5));
        p.setBrush(tier == 3 ? QColor("#55ff92") : QColor("#ff4059"));
        p.drawEllipse(dc, 11, 11);
        p.save();
        p.translate(ac);
        p.setBrush(Qt::NoBrush);
        for (int pass = 0; pass < 2; pass++) {
            p.setPen(QPen(pass ? QColor("#edffff") : QColor(0, 0, 0, 210), pass ? 1.4 : 3.4, Qt::SolidLine, Qt::RoundCap));
            for (int i = 0; i < 4; i++) { p.drawLine(0, 3, 0, 8); p.rotate(90); }
        }
        p.restore();
    } else {
        const double R = theme == CatButterfly ? 12 : 13;
        const QPointF tc(74, 45), ac(26, 34);
        auto targetSkin = [&](bool caught) {
            Skin s;
            s.R = R; s.t = 1.2; s.run = 1.0; s.pop = 1; s.bounce = 1;
            s.body = caught ? QColor("#55ff92") : QColor("#ff4059");
            s.locked = caught; s.moving = !caught && tier >= 2; s.facing = 1;
            if (tier == 1) s.hop = 3;
            return s;
        };
        auto aimSkin = [&](bool caught) {
            Skin s;
            s.R = R; s.t = 1.4; s.pop = 1;
            s.locked = caught; s.firing = caught; s.panic = tier == 3 ? .8 : 0;
            return s;
        };
        auto drawTarget = [&](const Skin &s) {
            p.save();
            p.translate(tc);
            switch (theme) {
            case ChickDog: drawChick(p, {0, 0}, s); break;
            case Sheepdog: drawSheep(p, {0, 0}, s); break;
            default: drawButterfly(p, {0, 0}, s); break;
            }
            p.restore();
        };
        auto drawAim = [&](const Skin &s) {
            p.save();
            p.translate(ac);
            switch (theme) {
            case ChickDog: drawDogAim(p, s); break;
            case Sheepdog: drawCollieAim(p, s); break;
            default: drawPawAim(p, s); break;
            }
            p.restore();
        };
        if (tier == 3) {
            drawTarget(targetSkin(true));
            std::vector<Particle> ps;
            auto add = [&](double x, double y, double sz, ParticleKind k, QColor c) {
                Particle q;
                q.pos = {x, y}; q.age = .12; q.life = 1; q.size = sz; q.kind = k; q.color = c; q.rot = .6;
                ps.push_back(q);
            };
            switch (theme) {
            case ChickDog:
                add(54, 26, 4.4, Feather, QColor(255, 255, 255, 235));
                add(93, 29, 4.0, Feather, QColor(255, 255, 255, 235));
                add(90, 60, 3.6, Feather, QColor(255, 224, 150));
                break;
            case Sheepdog:
                add(54, 26, 4.8, Puff, QColor("#fbf8f0"));
                add(95, 30, 4.2, Puff, QColor("#fbf8f0"));
                add(92, 61, 3.8, Puff, QColor("#ff9c9c"));
                break;
            default:
                add(52, 24, 4.6, Sparkle, gold);
                add(97, 26, 4.2, Sparkle, gold);
                add(92, 62, 3.8, Sparkle, QColor(255, 246, 170));
                break;
            }
            drawParticles(p, ps);
            if (theme == CatButterfly) {
                QColor glow("#55ff92");
                glow.setAlpha(70);
                p.setPen(Qt::NoPen);
                p.setBrush(glow);
                p.drawEllipse(tc, R * .92, R * .92);
            }
            drawAim(aimSkin(true));
        } else {
            drawTarget(targetSkin(false));
            if (tier == 1)
                drawBubble(p, QRectF(tc.x() - 24, tc.y() - R - 31, 48, 20),
                           theme == ChickDog ? "叽♪" : theme == Sheepdog ? "咩～" : "扑棱!");
            drawAim(aimSkin(false));
        }
    }
    const int stars = tier == 3 ? 3 : tier == 2 ? 2 : 0;
    for (int i = 0; i < stars; i++) {
        p.save();
        p.translate(97 - i * 15, 12);
        p.rotate(-12);
        const double r = 6.5;
        QPainterPath st;
        st.moveTo(0, -r); st.lineTo(r * .28, -r * .28); st.lineTo(r, 0); st.lineTo(r * .28, r * .28);
        st.lineTo(0, r); st.lineTo(-r * .28, r * .28); st.lineTo(-r, 0); st.lineTo(-r * .28, -r * .28);
        st.closeSubpath();
        p.setPen(QPen(QColor(120, 80, 0, 180), 1.1));
        p.setBrush(gold);
        p.drawPath(st);
        p.restore();
    }
    p.end();
    return pm;
}

// Shot-placement radar for the pause dialog: recent clicks relative to the target centre,
// normalised by the target radius (unit circle = target edge).
inline QPixmap aimRadar(const std::vector<QPointF> &clicks) {
    QPixmap pm(92, 92);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(70, 86, 104), 1.2));
    p.setBrush(QColor(28, 36, 47));
    p.drawRoundedRect(QRectF(1, 1, 90, 90), 8, 8);
    const QPointF c(46, 46);
    const double unit = 19.;
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(70, 90, 112), 1.));
    p.drawLine(c + QPointF(-40, 0), c + QPointF(40, 0));
    p.drawLine(c + QPointF(0, -40), c + QPointF(0, 40));
    p.setPen(QPen(QColor(100, 130, 150), 1.2, Qt::DashLine));
    p.drawEllipse(c, unit * 2, unit * 2);
    p.setPen(QPen(QColor("#65e5ca"), 1.6));
    p.setBrush(QColor(101, 229, 202, 28));
    p.drawEllipse(c, unit, unit);
    const int n = int(clicks.size());
    for (int i = 0; i < n && i < 30; i++) {
        QPointF o = clicks[i];
        // clamp outliers inside the frame
        const double mag = std::hypot(o.x(), o.y());
        if (mag > 2.0) o *= 2.0 / mag;
        const double recency = double(i + 1) / n;
        const bool hit = mag <= 1.0;
        QColor col = hit ? QColor("#55ff92") : QColor("#ffb347");
        col.setAlpha(int(70 + 170 * recency));
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        const double r = 1.8 + 1.6 * recency;
        p.drawEllipse(c + o * unit, r, r);
    }
    p.setPen(QColor("#9fb2c8"));
    QFont f = p.font();
    f.setPixelSize(9);
    p.setFont(f);
    p.drawText(QRectF(4, 76, 84, 12), Qt::AlignCenter, clicks.empty() ? QString("尚无落点") : QString("落点分布"));
    p.end();
    return pm;
}
