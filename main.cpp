#include <QtWidgets>
#include <X11/Xlib.h>
#include <algorithm>
#include <cmath>
#include <csignal>
#include <deque>
#include <memory>

static volatile std::sig_atomic_t interrupted = 0;
static void stop(int) { interrupted = 1; }

enum Mode { Flick, SlowLine, FastLine, SlowRandom, FastRandom, MovingClick, ModeCount };
static const QStringList names={"定位训练","慢速规律跟踪","快速规律跟踪","慢速不规律跟踪","快速不规律跟踪","移动定位"};
static bool tracking(int m) { return m>=SlowLine && m<=FastRandom; }
static bool regular(int m) { return m==SlowLine || m==FastLine; }

enum Theme { Classic, ChickDog, Sheepdog, CatButterfly, ThemeCount };
static const QStringList themeNames={"经典","小鸡与坏狗","牧羊犬与绵羊","猫爪与蝴蝶"};

struct Options {
    double gain = 1;
    int radius = 8, mode = Flick, range = 50, theme = Classic, aimSize = 100;
    std::array<int,ModeCount> speeds{0,160,540,160,540,240};
    QColor color = QColor("#ff4059");
    // Practice assists: visual aids only, never affect hit-testing or scoring.
    bool assistLine = false, assistEntry = false, assistTrail = false, assistScatter = false,
         assistSteady = false, assistLock = false, assistHeading = false, assistHud = false;
    double trailTime = .3;
    void load() {
        QSettings s;
        gain = qBound(.05, s.value("gain", gain).toDouble(), 5.);
        range = qBound(20, s.value("range",range).toInt(), 100);
        radius = qBound(3, s.value("radius",radius).toInt(), 40);
        aimSize = qBound(50, s.value("aimSize",aimSize).toInt(), 250);
        mode=qBound(0,s.value("mode",s.contains("speed")?int(MovingClick):int(Flick)).toInt(),int(ModeCount)-1);
        theme=qBound(0,s.value("theme",theme).toInt(),int(ThemeCount)-1);
        assistLine = s.value("assistLine", assistLine).toBool();
        assistEntry = s.value("assistEntry", assistEntry).toBool();
        assistTrail = s.value("assistTrail", assistTrail).toBool();
        assistScatter = s.value("assistScatter", assistScatter).toBool();
        assistSteady = s.value("assistSteady", assistSteady).toBool();
        assistLock = s.value("assistLock", assistLock).toBool();
        assistHeading = s.value("assistHeading", assistHeading).toBool();
        assistHud = s.value("assistHud", assistHud).toBool();
        trailTime = qBound(.15, s.value("trailTime", trailTime).toDouble(), .5);
        for (int i=1;i<ModeCount;i++) {
            QString key=i==MovingClick?"speed":QString("speed%1").arg(i);
            speeds[i]=qBound(i==MovingClick?0:1,s.value(key,speeds[i]).toInt(),1600);
        }
        QColor c(s.value("color", color.name()).toString());
        if (c.isValid()) color = c;
    }
    void save() const {
        QSettings s;
        s.setValue("gain",gain);
        s.setValue("range",range);
        s.setValue("radius",radius);
        s.setValue("aimSize",aimSize);
        s.setValue("mode",mode);
        s.setValue("theme",theme);
        s.setValue("assistLine",assistLine);
        s.setValue("assistEntry",assistEntry);
        s.setValue("assistTrail",assistTrail);
        s.setValue("assistScatter",assistScatter);
        s.setValue("assistSteady",assistSteady);
        s.setValue("assistLock",assistLock);
        s.setValue("assistHeading",assistHeading);
        s.setValue("assistHud",assistHud);
        s.setValue("trailTime",trailTime);
        for (int i=1;i<ModeCount;i++)
            s.setValue(i==MovingClick?"speed":QString("speed%1").arg(i),speeds[i]);
        s.setValue("color",color.name());
    }
};

#include "fx.h"

struct RoundState {
    Options opt;
    QPointF aim, dot, heading;
    std::vector<Particle> particles;
    double t = 0, spawnAge = 1, lockTime = 0, runPhase = 0, bounceAge = 1, taunt = 0, lockFx = 0;
    int streak = 0, facingSign = 1;
    double streakPop = 0, streakBroken = 0, comboTime = 0, swipe = -1;
    QPointF streakAt;
    bool wasLocked = false;
    struct Trace { double t; QPointF pos; };
    std::deque<Trace> aimTrace, dotTrace, devTrace;
    static constexpr double traceKeep = .6;
    double entryTimer = 0, entryAt = 0, holdTime = 0, devFade = 0, noteTime = 0;
    int entryCorr = 0, holdEntries = 0;
    bool entryHit = false, wasInside = false, holdInside = false;
    QString noteText;
    QPointF noteAt;
    static constexpr double noteDuration = 1.2;
    QPointF face{1, 0};
    static constexpr double popDuration = .18;
    static constexpr double tauntDuration = .7;
    static constexpr double comboDuration = 1.1;
    static constexpr double breakDuration = .75;
    static constexpr double swipeDuration = .28;
    bool themed() const { return opt.theme != Classic; }
    struct Stats {
        int shots=0,hits=0;
        double held=0,onTarget=0,seconds=0;
        QDateTime ended;
        // practice-assist bookkeeping (never used for scoring)
        int entryN=0, corrSum=0;
        double entrySum=0;
        std::vector<QPointF> clicks;   // click offsets relative to target centre, in target radii
        bool played() const { return shots>0 || held>0; }
        double points() const {
            if (shots) return 100.*hits/shots;
            return held>0 ? 100.*onTarget/held : 0.;
        }
    };
    std::array<Stats,ModeCount> stats{};
    bool firing=false;
    QPointF impact;
    double flash=0;
    static constexpr double duration=.18;
    bool aligned() const { return QLineF(dot,aim).length()<=opt.radius; }
    bool locked() const { return tracking(opt.mode) && firing && aligned(); }
    QColor hitColor() const {
        return opt.color.green()>220 && opt.color.red()<120 ? QColor("#ff53bb") : QColor("#55ff92");
    }
    bool scoped = false;
    QSize area;
    double remaining = 0;
    void turn() {
        auto rng = QRandomGenerator::global();
        double a = rng->generateDouble()*6.283185307;
        heading = {std::cos(a), std::sin(a)};
        remaining = .45 + rng->generateDouble()*.85;
        face = heading;
        if (qAbs(heading.x())>.25) facingSign = heading.x()>0 ? 1 : -1;
    }
    QRectF bounds() const {
        QSizeF screen(area);
        const double margin=opt.radius+2;
        QSizeF span=(screen*(opt.range/100.)-QSizeF(2*margin,2*margin)).expandedTo(QSizeF(0,0));
        return QRectF(QPointF((screen.width()-span.width())/2,(screen.height()-span.height())/2),span);
    }
    int direction=0;
    double travel=0;
    void advanceRegular(double distance) {
        // Each leg starts and ends at the center. Carry excess distance
        // into the next leg so turning never introduces a pause or jump.
        static const QPointF rays[]={{1,0},{1,1},{0,1},{-1,1},
                                     {-1,0},{-1,-1},{0,-1},{1,-1}};
        const QRectF box=bounds();
        travel+=distance;
        if (box.width()==0 && box.height()==0) {
            dot=box.center();
            travel=0;
            return;
        }
        for (;;) {
            QPointF ray=rays[direction];
            double scale=ray.x()==0 ? box.height()/2 :
                         ray.y()==0 ? box.width()/2 : qMin(box.width(),box.height())/2;
            QPointF offset=ray*scale;
            double length=std::hypot(offset.x(),offset.y());
            if (travel<2*length) {
                double fraction=travel/length;
                dot=box.center()+offset*(fraction<=1 ? fraction : 2-fraction);
                const double sgn = fraction<=1 ? 1. : -1.;
                face = ray*sgn;
                if (qAbs(ray.x())>.25) facingSign = (ray.x()*sgn)>0 ? 1 : -1;
                return;
            }
            travel-=2*length;
            direction=(direction+1)%8;
            if (themed() && length>0) burstAt(box.center(), 2, Puff, 55, dustColor());
        }
    }
    void spawn() {
        auto rng = QRandomGenerator::global();
        const QRectF box=bounds();
        double best=-1;
        for (int n=0;n<16;n++) {
            QPointF candidate(box.left()+rng->generateDouble()*box.width(),
                              box.top()+rng->generateDouble()*box.height());
            double distance=QLineF(candidate,aim).length();
            if (distance>best) { dot=candidate; best=distance; }
            if (best>qMax(60, opt.radius*3)) break;
        }
        turn();
        spawnAge = 0;
        entryTimer=0; entryHit=false; entryAt=0; entryCorr=0; wasInside=false;
    }
    void reset(QSize size) {
        area = size;
        aim = QPointF(size.width()/2.,size.height()/2.);
        scoped = firing = false;
        flash=0;
        particles.clear();
        t=0; spawnAge=1; lockTime=0; runPhase=0; bounceAge=1; taunt=0; lockFx=0;
        streak=0; face={1,0}; facingSign=1;
        streakPop=0; streakBroken=0; comboTime=0; swipe=-1; wasLocked=false;
        aimTrace.clear(); dotTrace.clear(); devTrace.clear();
        entryTimer=0; entryAt=0; entryCorr=0; entryHit=false; wasInside=false;
        holdTime=0; holdEntries=0; holdInside=false; devFade=0; noteTime=0; noteText.clear();
        if (regular(opt.mode)) {
            direction=0;
            travel=bounds().width()*.25;
            advanceRegular(0);
        } else spawn();
    }
    void advance(double seconds) {
        flash=qMax(0.,flash-seconds);
        t+=seconds;
        spawnAge=qMin(spawnAge+seconds,10.);
        taunt=qMax(0.,taunt-seconds);
        streakPop=qMax(0.,streakPop-seconds);
        streakBroken=qMax(0.,streakBroken-seconds);
        comboTime=qMax(0.,comboTime-seconds);
        if (swipe>=0) { swipe+=seconds/swipeDuration; if (swipe>=1) swipe=-1; }
        bounceAge=qMin(1.,bounceAge+seconds/.16);
        if (locked()) lockTime+=seconds; else lockTime=0;
        if (wasLocked && !locked() && themed() && opt.theme==Sheepdog) {
            // the lasso snaps when the dog loses its grip
            const double d=QLineF(dot,aim).length();
            const QPointF dir=d>1. ? (aim-dot)/d : QPointF(1,0);
            burstAt(dot+dir*(opt.radius+8.), 4, Puff, 90, hitColor().lighter(120));
        }
        wasLocked=locked();
        updateParticles(seconds);
        if (stats[opt.mode].played() || firing) stats[opt.mode].seconds+=seconds;
        if (noteTime>0) noteTime=qMax(0.,noteTime-seconds);
        if (devFade>0) {
            devFade=qMax(0.,devFade-seconds);
            if (devFade==0 && !(tracking(opt.mode) && firing)) devTrace.clear();
        }
        if (!tracking(opt.mode)) {
            const bool inside=aligned();
            if (!entryHit) {
                entryTimer+=seconds;
                if (inside) { entryHit=true; entryAt=entryTimer; wasInside=true; }
            } else {
                if (inside && !wasInside) entryCorr++;
                wasInside=inside;
            }
        }
        if (tracking(opt.mode) && firing) {
            holdTime+=seconds;
            const bool inside=aligned();
            if (inside && !holdInside) holdEntries++;
            holdInside=inside;
            if (opt.assistLock) pushDev();
        }
        if (opt.mode==Flick) { sampleTraces(); return; }
        if (tracking(opt.mode) && firing) {
            stats[opt.mode].held+=seconds;
            if (aligned()) stats[opt.mode].onTarget+=seconds;
        }
        const double speed=opt.speeds[opt.mode];
        if (themed() && speed>0)
            runPhase+=seconds*kTau*qBound(2.,speed/qMax(4.,opt.radius*3.5),14.);
        if (themed() && locked()) {
            lockFx-=seconds;
            if (lockFx<=0) { lockFx=.085; lockTrail(); }
        }
        if (regular(opt.mode)) {
            advanceRegular(speed*seconds);
            sampleTraces();
            return;
        }
        if ((remaining-=seconds)<=0) turn();
        dot += heading * (speed*seconds);
        const QRectF box=bounds();
        bool bounced=false;
        auto bounce = [&](qreal &x,qreal &v,double low,double high) {
            if (high<=low) { x=low; return; }
            while (x<low || x>high) {
                x = x<low ? 2*low-x : 2*high-x;
                v = -v;
                bounced=true;
            }
        };
        bounce(dot.rx(),heading.rx(),box.left(),box.right());
        bounce(dot.ry(),heading.ry(),box.top(),box.bottom());
        if (bounced) {
            bounceAge=0;
            if (themed() && speed>0) burstAt(dot, 2, Puff, 70, dustColor());
        }
        sampleTraces();
    }
    void pushTrace(std::deque<Trace> &q, QPointF pos) {
        if (!q.empty() && t-q.back().t < 1e-6) q.back().pos=pos;
        else q.push_back({t,pos});
        while (!q.empty() && t-q.front().t > traceKeep) q.pop_front();
        if (q.size()>400) q.pop_front();
    }
    void sampleTraces() {
        pushTrace(aimTrace, aim);
        pushTrace(dotTrace, dot);
    }
    void pushDev() {
        devTrace.push_back({t, aim-dot});
        while (!devTrace.empty() && t-devTrace.front().t > 1.0) devTrace.pop_front();
    }
    void finishHold() {
        if (holdTime>0.05 && opt.assistEntry) {
            const int breaks=qMax(0,holdEntries-1);
            stats[opt.mode].entryN++;
            stats[opt.mode].entrySum+=holdTime;
            stats[opt.mode].corrSum+=breaks;
            noteText=QString("按住 %1s · 断锁 %2 次").arg(holdTime,0,'f',1).arg(breaks);
            noteTime=noteDuration; noteAt=dot;
        }
        if (!devTrace.empty()) devFade=1.5;
        holdTime=0; holdEntries=0; holdInside=false;
    }
    QColor dustColor() const { return opt.theme==CatButterfly ? QColor(255,240,190) : QColor(229,218,201); }
    QColor sparkleColor() const { return (locked() ? hitColor() : opt.color).lighter(135); }
    int targetExtent() const {
        if (!themed()) return opt.radius + 7;
        return int(std::ceil(std::max(opt.radius*1.6, opt.radius+16.) + opt.radius*.5)) + 8;
    }
    QString tauntText() const {
        switch (opt.theme) {
        case ChickDog: return "叽♪";
        case Sheepdog: return "咩～";
        case CatButterfly: return "扑棱!";
        default: return {};
        }
    }
    QRectF tauntBox() const {
        const double w=48, h=20;
        const double bottom = dot.y() - opt.radius*1.42 - 8.;
        return QRectF(dot.x()-w/2, bottom-h, w, h);
    }
    QRectF streakBox() const {
        const double w=58, h=22;
        return QRectF(streakAt.x()-w/2, streakAt.y()-opt.radius-34, w, h);
    }
    QRectF breakBox() const {
        const double w=52, h=20;
        return QRectF(aim.x()-w/2, aim.y()-50, w, h);
    }
    bool lockLink() const { return locked() && opt.theme!=CatButterfly; }
    void burstAt(QPointF at, int count, ParticleKind kind, double speed, QColor color) {
        if (!themed()) return;
        auto *rng = QRandomGenerator::global();
        const double base = qBound(2.2, opt.radius*.32, 8.5);
        for (int i=0;i<count && int(particles.size())<90;i++) {
            Particle q;
            const double a = rng->generateDouble()*kTau;
            const double v = speed*(.3+rng->generateDouble()*.9);
            q.pos = at + QPointF((rng->generateDouble()-.5)*opt.radius*.4,
                                 (rng->generateDouble()-.5)*opt.radius*.4);
            q.vel = {std::cos(a)*v, std::sin(a)*v - (kind==Feather ? speed*.3 : 0)};
            q.life = kind==Sparkle ? .35+rng->generateDouble()*.35 : .55+rng->generateDouble()*.6;
            q.size = base*(.65+rng->generateDouble()*.5);
            q.rot = kind==Puff ? 0. : rng->generateDouble()*kTau;
            q.spin = kind==Puff ? 0. : (rng->generateDouble()-.5)*9.;
            q.kind = kind;
            q.color = color;
            particles.push_back(q);
        }
    }
    void lockTrail() {
        auto *rng = QRandomGenerator::global();
        switch (opt.theme) {
        case ChickDog:
            burstAt(dot + QPointF((rng->generateDouble()-.5)*opt.radius, opt.radius*1.2), 1, Puff, 45, dustColor());
            if (rng->bounded(3)==0) burstAt(dot, 1, Feather, 100, QColor(255,255,255,235));
            break;
        case Sheepdog:
            burstAt(dot - face*opt.radius*.9, 1, Puff, 40, QColor("#fbf8f0"));
            break;
        case CatButterfly:
            burstAt(dot + QPointF((rng->generateDouble()-.5)*opt.radius*1.4,
                                  (rng->generateDouble()-.5)*opt.radius*1.4), 1, Sparkle, 55, sparkleColor());
            break;
        default: break;
        }
    }
    void updateParticles(double dt) {
        for (auto &q : particles) {
            q.age += dt;
            const double drag = q.kind==Puff ? 3.8 : q.kind==Feather ? 2.1 : 3.2;
            q.vel *= std::exp(-drag*dt);
            if (q.kind==Feather) { q.vel.ry() += 120.*dt; q.pos.rx() += std::sin(q.age*8.+q.rot)*22.*dt; }
            else if (q.kind==Sparkle) q.vel.ry() += 20.*dt;
            q.pos += q.vel*dt;
            q.rot += q.spin*dt;
        }
        particles.erase(std::remove_if(particles.begin(),particles.end(),
            [](const Particle &q){ return q.age>=q.life; }), particles.end());
        if (particles.size()>120)
            particles.erase(particles.begin(), particles.begin()+(particles.size()-120));
    }
    Skin skin() const {
        Skin s;
        const double dist=QLineF(dot,aim).length();
        s.R=opt.radius;
        s.body=locked()?hitColor():opt.color;
        s.moving=opt.mode!=Flick && opt.speeds[opt.mode]>0;
        s.locked=locked();
        s.firing=firing;
        s.scoped=scoped;
        s.panic=qBound(0.,1.-(dist-opt.radius)/(opt.radius*2.5),1.);
        s.t=t; s.run=runPhase; s.held=lockTime; s.bounce=bounceAge;
        s.pop=spawnAge<popDuration ? easeOutBack(spawnAge/popDuration) : 1.;
        s.hop=taunt>0 ? std::sin(kPi*qBound(0.,(tauntDuration-taunt)/.3,1.))*opt.radius*.45 : 0.;
        s.streak=streak;
        s.swipe=swipe;
        if (dist>1e-6) s.look=qBound(-1.,(aim.x()-dot.x())/dist,1.);
        s.facing=opt.mode==Flick ? (aim.x()<dot.x() ? -1 : 1) : facingSign;
        return s;
    }
    // ── practice assists (visual only; never used for hit-testing or scoring) ──
    QPointF posAt(const std::deque<Trace> &q, double when) const {
        if (q.empty()) return QPointF();
        if (when<=q.front().t) return q.front().pos;
        for (size_t i=q.size(); i-->1;) {
            const Trace &a=q[i-1], &b=q[i];
            if (b.t>=when) {
                if (b.t<=a.t) return b.pos;
                const double k=qBound(0.,(when-a.t)/(b.t-a.t),1.);
                return a.pos+(b.pos-a.pos)*k;
            }
        }
        return q.back().pos;
    }
    double cursorSpeed() const {
        if (aimTrace.size()<2) return 0.;
        const double ago=qMax(aimTrace.front().t, t-.06);
        const double dt=t-ago;
        if (dt<1e-4) return 0.;
        return QLineF(posAt(aimTrace,ago),aim).length()/dt;
    }
    double cursorJitter() const {
        std::vector<double> v;
        for (size_t i=1;i<aimTrace.size();i++) {
            const Trace &a=aimTrace[i-1], &b=aimTrace[i];
            const double dt=b.t-a.t;
            if (dt<.004 || b.t<t-.3) continue;
            v.push_back(QLineF(a.pos,b.pos).length()/dt);
        }
        if (v.size()<2) return 0.;
        double mean=0; for (double x:v) mean+=x; mean/=v.size();
        double var=0; for (double x:v) var+=(x-mean)*(x-mean);
        return std::sqrt(var/v.size());
    }
    static QColor speedColor(double v) {
        const double k=qBound(0.,v/1200.,1.);
        if (k<.5) { const double u=k*2.; return QColor(int(255-165*u),int(255-35*u),255); }
        const double u=(k-.5)*2.; return QColor(int(90+165*u),int(220-140*u),int(255-185*u));
    }
    bool guideVisible() const {
        if (!opt.assistLine || firing) return false;
        return QLineF(aim,dot).length()>opt.radius;
    }
    bool headingVisible() const { return opt.assistHeading && tracking(opt.mode) && opt.speeds[opt.mode]>0; }
    bool lockAssistVisible() const { return opt.assistLock && tracking(opt.mode) && (firing || devFade>0); }
    QPointF guideLabelPos() const {
        const QPointF d=dot-aim;
        const double len=qMax(1e-6,std::hypot(d.x(),d.y()));
        const QPointF n(-d.y()/len,d.x()/len);
        QPointF c=(aim+dot)/2.+n*15.;
        // Slide the readout outward along the normal until it clears the target.
        const double hw=32., hh=12., clear=opt.radius+5.;
        for (int i=0;i<12;i++) {
            const double nx=qBound(c.x()-hw, dot.x(), c.x()+hw);
            const double ny=qBound(c.y()-hh, dot.y(), c.y()+hh);
            const double gap=std::hypot(nx-dot.x(), ny-dot.y());
            if (gap>=clear) break;
            c+=n*(clear-gap+1.);
        }
        return c;
    }
    QRectF guideLabelBox() const {
        const QPointF c=guideLabelPos();
        return QRectF(c.x()-32, c.y()-12, 64, 24);
    }
    QRectF noteBox() const {
        QFont f; f.setBold(true); f.setPixelSize(12);
        QFontMetrics fm(f);
        const double w=qMax(44.,fm.horizontalAdvance(noteText)+18.), h=18;
        return QRectF(noteAt.x()-w/2, noteAt.y()+opt.radius+12, w, h);
    }
    QRegion assistMarkings() const {
        QRegion m;
        // Accumulate point bounds by hand: QRectF treats 0x0 point rects as null.
        auto bounds=[&](QPointF first, double pad){
            double x0=first.x(), y0=first.y(), x1=first.x(), y1=first.y();
            return [=](QPointF p) mutable {
                x0=qMin(x0,p.x()); y0=qMin(y0,p.y()); x1=qMax(x1,p.x()); y1=qMax(y1,p.y());
                return QRectF(x0-pad,y0-pad,x1-x0+2*pad,y1-y0+2*pad).toAlignedRect();
            };
        };
        if (opt.assistTrail) {
            for (const auto *q : {&aimTrace,&dotTrace}) {
                if (q->empty()) continue;
                auto grow=bounds(q->front().pos, 8.);
                for (const Trace &s : *q) grow(s.pos);
                m+=grow(q->back().pos);
            }
        }
        if (guideVisible()) {
            m+=QRectF(aim,dot).normalized().adjusted(-12,-12,12,12).toAlignedRect();
            m+=guideLabelBox().toAlignedRect().adjusted(-3,-3,3,3);
        }
        if (headingVisible()) {
            const double ext=opt.radius*1.35+42.;
            m+=QRectF(dot.x()-ext,dot.y()-ext,2*ext,2*ext).toAlignedRect();
        }
        if (lockAssistVisible()) {
            auto grow=bounds(aim, 14.);
            grow(dot);
            for (const Trace &s : devTrace) grow(dot+s.pos);
            m+=grow(dot);
        }
        if (opt.assistSteady && aimTrace.size()>=2) m+=QRect(aim.toPoint()-QPoint(24,24),QSize(49,49));
        if (opt.assistHud) m+=QRect(6,6,196,62);
        if (noteTime>0 && !noteText.isEmpty()) m+=noteBox().toAlignedRect().adjusted(-4,-4,4,4);
        return m;
    }
    void drawTrail(QPainter &p) const {
        if (!opt.assistTrail) return;
        const double win=qBound(.15, opt.trailTime, .5);
        p.save();
        auto seg=[&](const std::deque<Trace> &q, bool target){
            for (size_t i=1;i<q.size();i++) {
                const Trace &a=q[i-1], &b=q[i];
                const double age=t-b.t, dt=b.t-a.t;
                if (age>win || dt<1e-4) continue;
                const double fade=qBound(0.,1.-age/win,1.);
                if (fade<=0.) continue;
                QColor col=target ? opt.color : speedColor(QLineF(a.pos,b.pos).length()/dt);
                col.setAlpha(int((target?135:220)*fade));
                p.setPen(QPen(col, target?1.6:2.2, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(a.pos,b.pos);
            }
        };
        p.setBrush(Qt::NoBrush);
        seg(dotTrace,true);
        seg(aimTrace,false);
        p.restore();
    }
    void drawHeadingArrow(QPainter &p) const {
        if (!headingVisible()) return;
        const QPointF d=face;
        const double len=std::hypot(d.x(),d.y());
        if (len<1e-6) return;
        const QPointF u=d/len, n(-u.y(),u.x());
        const double R=opt.radius;
        const QPointF a=dot+u*(R+6.), b=dot+u*(R+6.+14.+R*.35);
        QColor col=(locked()?hitColor():opt.color).lighter(115);
        col.setAlpha(225);
        p.save();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0,0,0,160), 3.4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(a,b);
        p.setPen(QPen(col, 1.8, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(a,b);
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        QPolygonF head;
        head << b+u*7.5 << b+n*4.4 << b-n*4.4;
        p.drawPolygon(head);
        p.restore();
    }
    void drawGuideLine(QPainter &p) const {
        if (!guideVisible()) return;
        const double R=opt.radius, dist=QLineF(aim,dot).length();
        const QPointF d=(dot-aim)/dist;
        const QPointF a=aim+d*std::min(dist*.35,14.), b=dot-d*(R+2.);
        if (QLineF(a,b).length()<2.) return;
        const QColor col=dist<1.5*R ? QColor("#55ff92") : dist<2.5*R ? QColor("#ffc84a") : QColor("#ff6b6b");
        p.save();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0,0,0,150), 3.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(a,b);
        QPen pen(col, 1.8, Qt::CustomDashLine, Qt::RoundCap);
        pen.setDashPattern({4., 4.});
        pen.setDashOffset(-std::fmod(t*22., 16.));
        p.setPen(pen);
        p.drawLine(a,b);
        p.setPen(QPen(col, 1.8));
        p.setBrush(QColor(20,24,30,150));
        p.drawEllipse(b, 2.8, 2.8);
        const QString txt=QString("%1 px").arg(int(std::lround(dist)));
        const QRectF box=guideLabelBox();
        QFont f=p.font(); f.setBold(true); f.setPixelSize(11); p.setFont(f);
        QPainterPath path; path.addText(0, 0, f, txt);
        const QRectF br=path.boundingRect();
        p.translate(box.center().x()-br.center().x(), box.center().y()-br.center().y());
        p.setPen(QPen(QColor(12,15,22,230), 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawPath(path);
        p.restore();
    }
    void drawLockAssist(QPainter &p) const {
        if (!lockAssistVisible()) return;
        const double R=opt.radius;
        const double fade=firing ? 1. : qBound(0., devFade/1.5, 1.);
        p.save();
        for (const Trace &s : devTrace) {
            const double age=t-s.t;
            if (age>1.0 || age<0.) continue;
            const bool inside=std::hypot(s.pos.x(),s.pos.y())<=R;
            QColor col=inside ? hitColor() : QColor("#ffc84a");
            col.setAlpha(int(210*(1.-age)*fade));
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            const double r=1.2+1.8*(1.-age);
            p.drawEllipse(dot+s.pos, r, r);
        }
        if (firing) {
            const QPointF rel=dot-aim;
            const double len=std::hypot(rel.x(),rel.y());
            if (len>2.) {
                const QPointF d=rel/len, n(-d.y(),d.x());
                const QColor col=aligned() ? hitColor() : QColor("#ffc84a");
                const double w=qBound(1.6, 1.6+3.2*(1.-qMin(1.,len/(R*2.))), 4.8);
                const QPointF tip=dot-d*(R*.2);
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(QColor(0,0,0,150), w+1.8, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(aim,tip);
                p.setPen(QPen(col, w, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(aim,tip);
                p.setPen(Qt::NoPen);
                p.setBrush(col);
                QPolygonF head;
                head << tip+d*8. << tip+n*4.4 << tip-n*4.4;
                p.drawPolygon(head);
            }
        }
        p.restore();
    }
    void drawSteady(QPainter &p) const {
        if (!opt.assistSteady || aimTrace.size()<2) return;
        const double moved=QLineF(aim, posAt(aimTrace, t-.08)).length();
        const double still=qBound(0., 1.-moved, 1.);
        if (still<=.02) return;
        const double rr=19.-3.*still, a=still*still;
        p.save();
        p.translate(aim);
        p.setBrush(Qt::NoBrush);
        for (int pass=0;pass<2;pass++) {
            p.setPen(QPen(pass ? QColor(160,235,255,int(235*a)) : QColor(0,0,0,int(150*a)),
                          pass?1.8:3.6, Qt::SolidLine, Qt::RoundCap));
            for (int i=0;i<4;i++)
                p.drawArc(QRectF(-rr,-rr,rr*2,rr*2), (45+90*i-22)*16, 44*16);
        }
        p.restore();
    }
    void drawNote(QPainter &p) const {
        if (noteTime<=0 || noteText.isEmpty()) return;
        p.save();
        p.setOpacity(qBound(0., noteTime/.25, 1.));
        drawTag(p, noteBox(), noteText, QColor(255,255,255,236), QColor(40,44,56));
        p.restore();
    }
    void drawHud(QPainter &p) const {
        if (!opt.assistHud) return;
        const double v=cursorSpeed(), j=cursorJitter();
        p.save();
        p.setPen(QPen(QColor(120,150,170,160),1.0));
        p.setBrush(QColor(16,20,28,195));
        p.drawRoundedRect(QRectF(10,10,186,54), 7, 7);
        QFont f=p.font(); f.setBold(true); f.setPixelSize(10); p.setFont(f);
        auto row=[&](double y, const QString &label, double val, double maxV, QColor col){
            p.setPen(QColor("#cfdcea"));
            p.drawText(QRectF(18,y,58,14), Qt::AlignVCenter|Qt::AlignLeft, label);
            const double k=qBound(0., val/maxV, 1.);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255,255,255,30));
            p.drawRoundedRect(QRectF(72,y+4,88,8), 4, 4);
            p.setBrush(col);
            p.drawRoundedRect(QRectF(72,y+4,88*qMax(.02,k),8), 4, 4);
            p.setPen(QColor("#eef6ff"));
            p.drawText(QRectF(162,y,28,14), Qt::AlignVCenter|Qt::AlignRight, QString::number(int(std::lround(val))));
        };
        row(14, "速度", v, 1600., speedColor(v));
        row(34, "抖动", j, 300., j<25 ? QColor("#65e5ca") : j<90 ? QColor("#ffc84a") : QColor("#ff6b6b"));
        p.restore();
    }
    void drawAssistsBack(QPainter &p) const {
        drawTrail(p);
        drawHeadingArrow(p);
        drawGuideLine(p);
        drawLockAssist(p);
    }
    void drawAssistsFront(QPainter &p) const {
        drawSteady(p);
        drawNote(p);
        drawHud(p);
    }
    double aimScale() const { return opt.aimSize/100.; }
    QRegion markings() const {
        QRegion marks;
        if (opt.theme==Classic) {
            int r=opt.radius+7;
            const int ar=int(std::ceil(23.*aimScale()))+2;
            marks=QRegion(QRect(dot.toPoint()-QPoint(r,r),QSize(2*r+1,2*r+1)))
                 + QRect(aim.toPoint()-QPoint(ar,ar),QSize(2*ar+1,2*ar+1));
        } else {
            int r=targetExtent();
            const int ar=int(std::ceil(34.*aimScale()))+2;
            marks=QRegion(QRect(dot.toPoint()-QPoint(r,r),QSize(2*r+1,2*r+1)))
                 + QRect(aim.toPoint()-QPoint(ar,ar),QSize(2*ar+1,2*ar+1));
            if (taunt>0) marks+=tauntBox().toAlignedRect().adjusted(-3,-3,3,8);
            if (streakPop>0) marks+=streakBox().toAlignedRect().adjusted(-6,-8,6,6);
            if (streakBroken>0) marks+=breakBox().toAlignedRect().adjusted(-4,-4,4,6);
            if (locked()) {
                const QRectF span=QRectF(aim,dot).normalized().adjusted(-12,-12,12,12);
                const double rr=opt.radius+18.;
                marks+=span.toAlignedRect();
                marks+=QRectF(dot.x()-rr,dot.y()-rr,2*rr+1,2*rr+1).toAlignedRect();
            }
            for (const auto &q : particles) {
                int e=int(std::ceil(q.size*2.4))+6;
                marks+=QRect(q.pos.toPoint()-QPoint(e,e),QSize(2*e+1,2*e+1));
            }
        }
        if (flash>0) {
            int f=opt.radius+21;
            marks+=QRect(impact.toPoint()-QPoint(f,f),QSize(2*f+1,2*f+1));
        }
        marks+=assistMarkings();
        return marks;
    }
    void drawTarget(QPainter &p) const {
        const Skin s=skin();
        switch (opt.theme) {
        case ChickDog: drawChick(p,dot,s); break;
        case Sheepdog: drawSheep(p,dot,s); break;
        case CatButterfly: drawButterfly(p,dot,s); break;
        default: break;
        }
    }
    void drawAim(QPainter &p) const {
        const Skin s=skin();
        p.save();
        p.translate(aim);
        if (opt.aimSize!=100) p.scale(aimScale(), aimScale());
        switch (opt.theme) {
        case ChickDog: drawDogAim(p,s); break;
        case Sheepdog: drawCollieAim(p,s); break;
        case CatButterfly:
            if (swipe>=0) drawSwipeMarks(p,swipe);
            drawPawAim(p,s);
            break;
        default: break;
        }
        // Skinned cursors replace the crosshair: the skin's centre marks the
        // aim point, and the scoped state is shown by the ring around it.
        if (scoped) {
            p.setBrush(Qt::NoBrush);
            for (int pass=0;pass<2;pass++) {
                p.setPen(QPen(pass?QColor("#edffff"):QColor(0,0,0,210),pass?1.4:3.4,Qt::SolidLine,Qt::RoundCap));
                p.drawEllipse(QPointF(),16,16);
            }
        }
        p.restore();
    }
    void input(const XEvent &e, QPoint &last, QPoint center, bool &warping) {
        if (e.type==MotionNotify) {
            QPoint pos(e.xmotion.x,e.xmotion.y);
            if (warping && pos==center) warping=false;
            else {
                aim += QPointF(pos-last)*opt.gain;
                aim.setX(qBound(0.,aim.x(),area.width()-1.));
                aim.setY(qBound(0.,aim.y(),area.height()-1.));
                pushTrace(aimTrace, aim);
            }
            last=pos;
        } else if (e.type==ButtonPress || e.type==ButtonRelease) {
            if (e.xbutton.button==Button3) scoped=e.type==ButtonPress;
            if (e.xbutton.button==Button1) {
                firing=e.type==ButtonPress;
                if (firing && themed() && opt.theme==CatButterfly) swipe=0;
                if (!firing && tracking(opt.mode)) finishHold();
                if (!firing || tracking(opt.mode)) return;
                stats[opt.mode].shots++;
                if (aligned()) {
                    stats[opt.mode].hits++;
                    impact=dot;
                    flash=duration;
                    if (opt.assistScatter) {
                        auto &c=stats[opt.mode].clicks;
                        c.push_back((aim-dot)/qMax(1,opt.radius));
                        if (c.size()>30) c.erase(c.begin());
                    }
                    if (opt.assistEntry) {
                        const double et=entryHit ? entryAt : entryTimer;
                        stats[opt.mode].entryN++;
                        stats[opt.mode].entrySum+=et;
                        stats[opt.mode].corrSum+=entryCorr;
                        noteText=QString("%1s · %2 次修正").arg(et,0,'f',2).arg(entryCorr);
                        noteTime=noteDuration; noteAt=dot;
                    }
                    if (themed()) {
                        streak++;
                        taunt=0;
                        streakPop=duration*1.6;
                        streakAt=dot;
                        comboTime=comboDuration;
                        const bool gold=streak>=3;
                        switch (opt.theme) {
                        case ChickDog: {
                            burstAt(dot, 9, Feather, 230, QColor(255,255,255,235));
                            if (gold) burstAt(dot, 3+streak/2%5, Feather, 280, QColor("#ffd34d"));
                            burstAt(dot, 4, Puff, 90, QColor(255,224,150));
                            break;
                        }
                        case Sheepdog: {
                            burstAt(dot, 10, Puff, 150, QColor("#fbf8f0"));
                            if (gold) burstAt(dot, 3+streak/2%5, Puff, 190, QColor("#ffd34d"));
                            burstAt(dot, 4, Puff, 110, opt.color.lighter(125));
                            break;
                        }
                        case CatButterfly: {
                            burstAt(dot, 10, Sparkle, 190, sparkleColor());
                            if (gold) burstAt(dot, 3+streak/2%5, Sparkle, 240, QColor("#ffd34d"));
                            burstAt(dot, 4, Sparkle, 110, QColor(255,246,170));
                            break;
                        }
                        default: break;
                        }
                    }
                    spawn();
                } else {
                    if (opt.assistScatter) {
                        auto &c=stats[opt.mode].clicks;
                        c.push_back((aim-dot)/qMax(1,opt.radius));
                        if (c.size()>30) c.erase(c.begin());
                    }
                    entryTimer=0; entryHit=false; entryAt=0; entryCorr=0; wasInside=false;
                    if (themed()) {
                        if (streak>0) {
                            streakBroken=breakDuration;
                            burstAt(aim, qMin(3+streak, 8), Puff, 130, QColor(150,160,175));
                        }
                        streak=0;
                        comboTime=0;
                        taunt=tauntDuration;
                        switch (opt.theme) {
                        case ChickDog:
                            burstAt(aim, 3, Feather, 110, QColor(255,255,255,235));
                            burstAt(aim, 2, Puff, 70, dustColor());
                            break;
                        case Sheepdog: burstAt(aim, 3, Puff, 90, dustColor()); break;
                        case CatButterfly: burstAt(aim, 4, Sparkle, 120, QColor(255,246,170)); break;
                        default: break;
                        }
                    }
                }
            }
        }
    }
    void draw(QPainter &p) const {
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(QRect(QPoint(),area),Qt::transparent);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.setRenderHint(QPainter::Antialiasing);
        drawAssistsBack(p);
        if (!themed()) {
            p.setPen(QPen(QColor(0,0,0,185),1.5));
            p.setBrush(locked()?hitColor():opt.color);
            p.drawEllipse(dot,opt.radius,opt.radius);
            if (locked() || flash>0) {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(hitColor(),2));
                if (locked()) p.drawEllipse(dot,opt.radius+4,opt.radius+4);
                if (flash>0) {
                    double k=flash/duration;
                    p.setOpacity(k);
                    double r=opt.radius+2+16*(1-k);
                    p.drawEllipse(impact,r,r);
                    p.setOpacity(1);
                }
            }
            p.save();
            p.translate(aim);
            if (opt.aimSize!=100) p.scale(aimScale(), aimScale());
            p.setBrush(Qt::NoBrush);
            for (int pass=0;pass<2;pass++) {
                p.setPen(QPen(pass?QColor("#edffff"):QColor(0,0,0,210),pass?1.4:3.4,Qt::SolidLine,Qt::RoundCap));
                if (scoped) p.drawEllipse(QPointF(),16,16);
                for (int i=0;i<4;i++) {
                    p.drawLine(0,scoped?5:3,0,scoped?20:8);
                    p.rotate(90);
                }
                if (scoped) p.drawPoint(0,0);
            }
            p.restore();
            drawAssistsFront(p);
            return;
        }
        drawParticles(p, particles);
        if (locked()) drawLockLink(p, aim, dot, opt.radius, opt.theme, hitColor(), t);
        drawTarget(p);
        if (locked() || flash>0) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(hitColor(),2));
            if (locked()) {
                if (opt.theme==Sheepdog) {
                    p.save();
                    p.translate(dot);
                    p.rotate(lockTime*140.);
                    p.setPen(QPen(hitColor(),2.2,Qt::DashLine));
                    p.drawEllipse(QPointF(),opt.radius+5,opt.radius+5);
                    p.restore();
                } else if (opt.theme==CatButterfly) {
                    const double rr=opt.radius+4+1.5*std::sin(t*14.);
                    p.drawEllipse(dot,rr,rr);
                } else {
                    p.drawEllipse(dot,opt.radius+4,opt.radius+4);
                }
                // sustained locks add rings: 1 s -> steady, 2.5 s -> pulsing, 5 s -> two rings
                const int tier=lockTime>=5.?.3:lockTime>=2.5?.2:lockTime>=1.?.1:0;
                if (tier>=1 && opt.theme!=Sheepdog) {
                    p.setPen(QPen((tier>=3?QColor("#ffd34d"):hitColor()).lighter(120),1.6));
                    p.setOpacity(.55+.35*std::sin(t*10.));
                    p.drawEllipse(dot,opt.radius+10+1.2*std::sin(t*8.),opt.radius+10+1.2*std::sin(t*8.));
                    if (tier>=3) {
                        p.setPen(QPen(hitColor(),1.4));
                        p.drawEllipse(dot,opt.radius+14,opt.radius+14);
                    }
                    p.setOpacity(1);
                }
            }
            if (flash>0) {
                double k=flash/duration;
                p.setOpacity(k);
                double r=opt.radius+2+16*(1-k);
                p.drawEllipse(impact,r,r);
                p.setOpacity(1);
            }
        }
        if (spawnAge<popDuration*1.6) {
            const double k=spawnAge/(popDuration*1.6);
            p.setBrush(Qt::NoBrush);
            p.setOpacity((1.-k)*.65);
            p.setPen(QPen((locked()?hitColor():opt.color).lighter(125),2));
            const double rr=opt.radius+4+12*k;
            p.drawEllipse(dot,rr,rr);
            p.setOpacity(1);
        }
        if (taunt>0) {
            p.setOpacity(qBound(0.,taunt/.2,1.));
            drawBubble(p,tauntBox(),tauntText());
            p.setOpacity(1);
        }
        if (streakBroken>0) {
            p.setOpacity(qBound(0.,streakBroken/(breakDuration*.4),1.));
            drawTag(p,breakBox(),"断连…",QColor(120,130,145,230),QColor(255,255,255),.88+.12*streakBroken/breakDuration);
            p.setOpacity(1);
        }
        if (streakPop>0 && streak>=2) {
            const double full=duration*1.6;
            const double k=1.-streakPop/full;
            const bool gold=streak>=5;
            drawTag(p,streakBox(),QString("x%1 连击!").arg(streak),
                    gold?QColor(255,211,77):hitColor().lighter(115),
                    gold?QColor(70,40,0):QColor(12,40,24),
                    .7+.3*easeOutBack(qBound(0.,k/.55,1.)));
        }
        drawAim(p);
        drawAssistsFront(p);
    }
};

#include "history.h"

class Overlay : public QWidget {
    Display *display;
    QTimer frame;
    QElapsedTimer elapsed;
    QPoint center,last,original;
    QSize pixels;
    bool grabbed=false, warping=false, starting=true;
public:
    RoundState &game;
    bool settings=false;
    QString failure;
    Overlay(Display *d,RoundState &g): QWidget(nullptr,Qt::Window|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint),
        display(d),game(g) {
        setAttribute(Qt::WA_TranslucentBackground);
        setCursor(Qt::BlankCursor);
        setWindowTitle("Dot Aim · Esc 退出 · F1 设置");
        setFocusPolicy(Qt::StrongFocus);
        auto screen=QGuiApplication::screenAt(QCursor::pos());
        if (!screen) screen=QGuiApplication::primaryScreen();
        setGeometry(screen->geometry());
        game.reset(size());
        frame.setTimerType(Qt::PreciseTimer);
        connect(&frame,&QTimer::timeout,this,[this]{tick();});
    }
    void start() {
        showFullScreen();
        activateWindow();
        elapsed.start();
        frame.start(8);
    }
    ~Overlay() override { release(); }
private:
    void release() {
        frame.stop();
        if (!grabbed) return;
        XUngrabPointer(display,CurrentTime);
        XWarpPointer(display,None,DefaultRootWindow(display),0,0,0,0,original.x(),original.y());
        XSync(display,False);
        grabbed=false;
    }
    void abortTraining(QString reason) {
        failure=reason;
        close();
    }
    void beginCapture() {
        if (!isActiveWindow() || !windowHandle()->isExposed()) {
            if (elapsed.elapsed()>1500) abortTraining("未能激活训练窗口，请重新启动。");
            return;
        }
        int screen=DefaultScreen(display);
        QByteArray selection="_NET_WM_CM_S"+QByteArray::number(screen);
        if (!XGetSelectionOwner(display,XInternAtom(display,selection.constData(),False))) {
            abortTraining("请开启桌面合成效果，以便显示透明背景。");
            return;
        }
        Window w=winId(),root,child;
        int x,y,rx,ry;
        unsigned mask;
        XWindowAttributes attr;
        if (!XGetWindowAttributes(display,w,&attr) || attr.depth!=32 ||
            !XQueryPointer(display,w,&root,&child,&rx,&ry,&x,&y,&mask)) {
            abortTraining("当前屏幕不支持透明训练窗口。");
            return;
        }
        if (XGrabPointer(display,w,False,PointerMotionMask|ButtonPressMask|ButtonReleaseMask,
                         GrabModeAsync,GrabModeAsync,w,None,CurrentTime)!=GrabSuccess) {
            abortTraining("无法独占鼠标，已停止训练。请松开鼠标按键后重试。");
            return;
        }
        grabbed=true;
        original={rx,ry};
        pixels={attr.width,attr.height};
        center={attr.width/2,attr.height/2};
        last=center;
        XWarpPointer(display,None,w,0,0,0,0,center.x(),center.y());
        XSync(display,False);
        game.reset(size());
        starting=false;
        elapsed.restart();
        update();
    }
    QRegion markings() const { return game.markings(); }
    void tick() {
        if (interrupted) {close(); return;}
        if (starting) {beginCapture(); return;}
        if (!isActiveWindow() || size()!=game.area || !windowHandle()->isExposed()) {
            close();
            return;
        }
        const auto before=markings();
        while (XPending(display)) {
            XEvent e;
            XNextEvent(display,&e);
            if (e.xany.window==winId()) game.input(e,last,center,warping);
        }
        if (!warping && (last.x()<64 || last.y()<64 ||
            last.x()>pixels.width()-64 || last.y()>pixels.height()-64)) {
            warping=true;
            XWarpPointer(display,None,winId(),0,0,0,0,center.x(),center.y());
            XFlush(display);
        }
        double dt=elapsed.nsecsElapsed()/1e9;
        elapsed.restart();
        game.advance(qMin(.05,dt));
        update(before | markings());
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        if (grabbed) game.draw(p);
        else p.fillRect(rect(),Qt::transparent);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->isAutoRepeat()) return;
        if (e->key()==Qt::Key_Escape) close();
        if (e->key()==Qt::Key_F1) {settings=true; close();}
    }
    void closeEvent(QCloseEvent *e) override {
        release();
        QWidget::closeEvent(e);
    }
};

static bool configure(RoundState &g, History &history) {
    QDialog dialog;
    dialog.setWindowTitle("Dot Aim  ·  设置");
    dialog.setMinimumWidth(390);
    dialog.setStyleSheet(R"(
        QDialog {background:#171d26}
        QLabel {color:#e3ecf7; font-size:14px}
        QSpinBox,QDoubleSpinBox,QComboBox,QPushButton {
            background:#293341; color:#eef6ff; border-radius:6px; padding:8px; min-width:105px;
        }
        QPushButton:default {background:#65e5ca; color:#102627; font-weight:bold}
        QPushButton:hover {border:1px solid #65e5ca}
        QAbstractItemView {background:#293341; color:white}
        QCheckBox {color:#e3ecf7; spacing:6px}
        QGroupBox {color:#9fb2c8; border:1px solid #2c3948; border-radius:6px; margin-top:10px; padding-top:8px}
        QGroupBox::title {subcontrol-origin:margin; left:10px; padding:0 4px}
    )");
    QVBoxLayout outer(&dialog);
    outer.setContentsMargins(0,0,0,0);
    outer.setSpacing(0);
    QScrollArea scroll;
    scroll.setWidgetResizable(true);
    scroll.setFrameShape(QFrame::NoFrame);
    scroll.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll.setStyleSheet("QScrollArea{background:#171d26;border:0} QScrollArea>QWidget>QWidget{background:#171d26}");
    QWidget content;
    QFormLayout form(&content);
    form.setContentsMargins(24,22,24,14);
    form.setSpacing(14);
    form.setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    scroll.setWidget(&content);
    outer.addWidget(&scroll, 1);
    form.addRow(new QLabel("<b style='font-size:20px'>训练已暂停</b>　鼠标已释放"));
    QComboBox mode;
    mode.addItems(names);
    mode.setCurrentIndex(g.opt.mode);
    form.addRow("训练模式",&mode);
    QLabel score,hint,badge,radar,assistInfo;
    form.addRow(&score);
    {
        QHBoxLayout *row=new QHBoxLayout;
        row->setSpacing(10);
        row->addWidget(&badge,0,Qt::AlignTop);
        row->addWidget(&radar,0,Qt::AlignTop);
        QVBoxLayout *col=new QVBoxLayout;
        hint.setWordWrap(true);
        assistInfo.setWordWrap(true);
        assistInfo.setStyleSheet("color:#65e5ca");
        col->addWidget(&hint);
        col->addWidget(&assistInfo);
        row->addLayout(col,1);
        form.addRow(row);
    }
    QHBoxLayout actions;
    QPushButton finish("结算本轮"),records("训练记录");
    actions.addWidget(&finish);
    actions.addWidget(&records);
    form.addRow(&actions);
    finish.setEnabled(g.stats[g.opt.mode].played());
    QObject::connect(&records,&QPushButton::clicked,[&]{history.show(mode.currentIndex(),&dialog);});
    QComboBox theme;
    theme.addItems(themeNames);
    theme.setCurrentIndex(g.opt.theme);
    QDoubleSpinBox gain;
    gain.setRange(.05,5);
    gain.setSingleStep(.05);
    gain.setValue(g.opt.gain);
    gain.setSuffix(" ×");
    form.addRow("鼠标灵敏度",&gain);
    QSpinBox range,radius,aimSize,speed;
    range.setRange(20,100);
    range.setSingleStep(5);
    range.setSuffix(" %");
    range.setValue(g.opt.range);
    range.setToolTip("目标在屏幕中央活动，宽和高按同一比例缩放，所有模式共用。");
    form.addRow("活动范围（宽和高）",&range);
    radius.setRange(3,40);
    radius.setSuffix(" px");
    radius.setValue(g.opt.radius);
    form.addRow("目标半径",&radius);
    aimSize.setRange(50,250);
    aimSize.setSingleStep(10);
    aimSize.setSuffix(" %");
    aimSize.setValue(g.opt.aimSize);
    aimSize.setToolTip("准星和主题皮肤的整体大小，同时缩放右键环形准星，不影响判定、评分与目标大小。");
    form.addRow("准星大小",&aimSize);
    auto speeds=g.opt.speeds;
    speed.setSingleStep(20);
    speed.setSuffix(" px/s");
    auto selectMode=[&](int m){
        QSignalBlocker block(&speed);
        speed.setRange(tracking(m)?1:0,1600);
        speed.setSpecialValueText(tracking(m)?"":"静止");
        speed.setValue(speeds[m]);
        speed.setEnabled(m!=Flick);
        const auto &st=g.stats[g.opt.mode];
        if (st.played()) {
            QString detail=tracking(g.opt.mode)
                ? QString("跟准 %1 / %2 秒").arg(st.onTarget,0,'f',2).arg(st.held,0,'f',2)
                : QString("命中 %1 / %2 次").arg(st.hits).arg(st.shots);
            score.setText(QString("本轮 · %1　<b style='color:#65e5ca'>%2 分</b>　%3")
                .arg(names[g.opt.mode]).arg(st.points(),0,'f',1).arg(detail));
        } else score.setText("尚未开始新一轮　满分 100 分");
        hint.setText(regular(m)?"按住左键跟踪小点，每回到中心顺时针转 45°。":
            tracking(m)?"按住左键跟随随机变向的小点，跟准时变色。":
            "左键单击目标，命中后出现光环并刷新位置。");
        badge.setPixmap(roundBadge(theme.currentIndex(),st.points(),st.played()));
        const bool track=tracking(g.opt.mode);
        if (g.opt.assistScatter && !track && !st.clicks.empty()) {
            radar.setPixmap(aimRadar(st.clicks));
            radar.setVisible(true);
        } else {
            radar.setPixmap(QPixmap());
            radar.setVisible(false);
        }
        if (g.opt.assistEntry && st.entryN>0) {
            assistInfo.setText(track
                ? QString("按住 %1 次 · 平均每次断锁 %2 次").arg(st.entryN).arg(double(st.corrSum)/st.entryN,0,'f',1)
                : QString("平均首次进入 %1s · 平均修正 %2 次（%3 次命中）")
                    .arg(st.entrySum/st.entryN,0,'f',2).arg(double(st.corrSum)/st.entryN,0,'f',1).arg(st.entryN));
        } else assistInfo.setText("");
    };
    QObject::connect(&finish,&QPushButton::clicked,[&]{
        double points=g.stats[g.opt.mode].points();
        if (!history.finish(g)) {
            QMessageBox::warning(&dialog,"成绩保存失败",history.lastError());
            return;
        }
        finish.setEnabled(false);
        score.setText(QString("已保存 · %1　%2 分").arg(names[g.opt.mode]).arg(points,0,'f',1));
        badge.setPixmap(roundBadge(theme.currentIndex(),points,true));
        radar.setPixmap(QPixmap());
        radar.setVisible(false);
        assistInfo.setText("");
    });
    QObject::connect(&mode,QOverload<int>::of(&QComboBox::currentIndexChanged),selectMode);
    QObject::connect(&speed,QOverload<int>::of(&QSpinBox::valueChanged),[&](int v){speeds[mode.currentIndex()]=v;});
    selectMode(g.opt.mode);
    form.addRow("移动速度",&speed);
    QLabel themeHint;
    themeHint.setWordWrap(true);
    themeHint.setStyleSheet("color:#9fb2c8");
    auto describeTheme=[&](int t){
        static const QStringList desc={
            "原始极简外观，适合专注成绩。",
            "目标是逃跑的小鸡，准星是追它的坏狗：靠近会冒汗，锁定会扑腾，命中爆羽毛，打空会被嘲笑。",
            "目标是受惊的绵羊，准星是牧羊犬：锁定后变成旋转的套索圈，命中飘羊毛。",
            "目标是蝴蝶，准星是猫爪：靠近会侧身躲开，锁定冒闪粉，命中炸成星屑。"};
        themeHint.setText(desc.value(t));
        const auto &st=g.stats[g.opt.mode];
        badge.setPixmap(roundBadge(t,st.points(),st.played()));
    };
    QObject::connect(&theme,QOverload<int>::of(&QComboBox::currentIndexChanged),describeTheme);
    describeTheme(g.opt.theme);
    form.addRow("主题",&theme);
    form.addRow(&themeHint);
    QComboBox color;
    for (auto pair : {std::make_pair("珊瑚红","#ff4059"),std::make_pair("薄荷绿","#36f9ac"),
                      std::make_pair("天空蓝","#35baff"),std::make_pair("亮黄色","#ffdc35")}) {
        QPixmap icon(16,16);
        icon.fill(QColor(pair.second));
        color.addItem(QIcon(icon),pair.first,pair.second);
    }
    color.setCurrentIndex(qMax(0,color.findData(g.opt.color.name())));
    form.addRow("目标颜色",&color);
    struct AssistItem { const char *label; bool Options::*field; const char *tip; };
    static const AssistItem items[] = {
        {"连线与偏差", &Options::assistLine, "准星与目标之间画出最近直线并显示距离（px），越近颜色由红变橙再变绿；按住左键时隐藏。"},
        {"过冲与修正", &Options::assistEntry, "命中时显示首次进入用时和回拉修正次数；跟踪模式松开时显示断锁次数，暂停面板给出平均值。"},
        {"准星拖影", &Options::assistTrail, "显示准星与目标最近一段轨迹，准星速度越快颜色越红。"},
        {"停稳提示", &Options::assistSteady, "准星在 80 毫秒内几乎不动时，周围出现收拢的四段弧。"},
        {"锁定偏差", &Options::assistLock, "跟踪时用箭头显示准星到目标的偏差方向，并保留最近 1 秒的偏移散点；松开后短暂显示。"},
        {"方向箭头", &Options::assistHeading, "跟踪时在目标前方画出当前移动方向的箭头。"},
        {"速度与抖动", &Options::assistHud, "左上角显示当前鼠标速度与抖动幅度。"},
        {"落点分布", &Options::assistScatter, "记录每次点击相对目标中心的偏移，暂停面板显示落点雷达图。"},
    };
    QGroupBox assist("练习辅助（仅视觉提示，不影响判定与计分）");
    QGridLayout *ag=new QGridLayout(&assist);
    ag->setContentsMargins(12,16,12,10);
    ag->setHorizontalSpacing(18);
    ag->setVerticalSpacing(6);
    QVector<QCheckBox*> assistBoxes;
    for (int i=0;i<int(sizeof(items)/sizeof(items[0]));i++) {
        QCheckBox *cb=new QCheckBox(items[i].label);
        cb->setChecked(g.opt.*(items[i].field));
        cb->setToolTip(items[i].tip);
        ag->addWidget(cb, i/2, i%2);
        assistBoxes.push_back(cb);
    }
    QSpinBox trailMs;
    trailMs.setRange(150,500);
    trailMs.setSingleStep(50);
    trailMs.setValue(int(std::lround(g.opt.trailTime*1000.)));
    trailMs.setSuffix(" ms");
    trailMs.setToolTip("准星与目标拖影保留的时长。");
    ag->addWidget(new QLabel("拖影时长"), 4, 0);
    ag->addWidget(&trailMs, 4, 1, Qt::AlignLeft);
    form.addRow(&assist);
    form.addRow(new QLabel("按住右键切换准星\nF1 暂停并设置　 Esc 退出"));
    QDialogButtonBox buttons;
    buttons.addButton("退出",QDialogButtonBox::RejectRole);
    buttons.addButton("保存并继续",QDialogButtonBox::AcceptRole)->setDefault(true);
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    QHBoxLayout *btnRow=new QHBoxLayout;
    btnRow->setContentsMargins(24,10,24,18);
    btnRow->addWidget(&buttons);
    outer.addLayout(btnRow);
    {
        const QScreen *scr=QGuiApplication::primaryScreen();
        const int maxH=scr ? int(scr->availableGeometry().height()*.9) : 820;
        dialog.resize(470, qMin(dialog.sizeHint().height(), maxH));
    }
    while (true) {
        if (!dialog.exec()) return false;
        const auto &old=g.opt;
        bool changed=old.mode!=mode.currentIndex() || old.gain!=gain.value()
            || old.radius!=radius.value() || old.range!=range.value()
            || old.speeds[old.mode]!=speeds[old.mode];
        if (!changed || history.finish(g)) break;
        QMessageBox::warning(&dialog,"成绩保存失败",history.lastError());
    }
    g.opt.gain=gain.value();
    g.opt.range=range.value();
    g.opt.radius=radius.value();
    g.opt.aimSize=aimSize.value();
    g.opt.mode=mode.currentIndex();
    g.opt.speeds=speeds;
    g.opt.theme=theme.currentIndex();
    g.opt.color=QColor(color.currentData().toString());
    for (int i=0;i<assistBoxes.size();i++)
        g.opt.*(items[i].field)=assistBoxes[i]->isChecked();
    g.opt.trailTime=trailMs.value()/1000.;
    g.opt.save();
    return true;
}

static int test() {
    RoundState g;
    g.reset({800,600});
    g.opt.gain=.5;
    QPoint center(400,300),last=center;
    bool warp=false;
    XEvent e{};
    auto move=[&](int x,int y){
        e.type=MotionNotify; e.xmotion.x=x; e.xmotion.y=y;
        g.input(e,last,center,warp);
    };
    auto click=[&](int button,int type){
        e.type=type; e.xbutton.button=button;
        g.input(e,last,center,warp);
    };
    auto render=[&]{
        QImage image(g.area,QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::black);
        QPainter p(&image);
        g.draw(p);
        p.end();
        return image;
    };
#define CHECK(expr) do { if (!(expr)) {qCritical()<<"Failed:" << #expr; return 1;} } while(false)
    move(420,320);
    CHECK(g.aim==QPointF(410,310));
    warp=true;
    move(400,300);
    CHECK(!warp && g.aim==QPointF(410,310));
    g.dot={100,100};
    auto normal=render();
    CHECK(normal.pixelColor(10,10).alpha()==0 && normal.pixelColor(100,100)==g.opt.color);
    click(Button3,ButtonPress);
    CHECK(g.scoped && render()!=normal && g.dot==QPointF(100,100));
    move(420,320);
    CHECK(g.aim==QPointF(420,320));
    click(Button3,ButtonRelease);
    click(Button4,ButtonPress);
    CHECK(!g.scoped && !g.stats[Flick].shots);
    click(Button1,ButtonPress);
    CHECK(g.stats[Flick].shots==1 && g.stats[Flick].hits==0);
    g.dot=g.aim;
    click(Button1,ButtonPress);
    click(Button1,ButtonRelease);
    CHECK(g.stats[Flick].hits==1 && g.stats[Flick].shots==2 && g.dot!=g.aim);
    CHECK(g.flash>0 && g.impact==g.aim);
    auto stationary=g.dot;
    auto ring=render();
    g.advance(.2);
    CHECK(!g.flash && g.dot==stationary && ring!=render());
    for (int m=SlowLine;m<=FastRandom;m++) {
        g.opt.mode=m;
        g.reset({800,600});
        // Align the pixel sample so antialiased crosshair edges cannot tint it.
        g.dot=g.dot.toPoint();
        auto start=g.dot;
        g.aim=g.dot;
        click(Button1,ButtonPress);
        CHECK(g.locked() && render().pixelColor(g.dot.toPoint())==g.hitColor());
        g.advance(.01);
        CHECK(g.stats[m].onTarget==.01 && g.stats[m].shots==0);
        if (regular(m)) CHECK(g.dot==start+QPointF(g.opt.speeds[m]*.01,0));
        g.aim={-100,-100};
        g.advance(.01);
        CHECK(!g.locked() && g.stats[m].held==.02 && g.stats[m].onTarget==.01);
        click(Button1,ButtonRelease);
        g.advance(.01);
        CHECK(g.stats[m].held==.02);
        if (regular(m)) {
            g.reset({800,600});
            const QPointF centerPoint=g.bounds().center();
            const double speed=g.opt.speeds[m];
            const QPointF ends[]={{190,0},{140,140},{0,140},{-140,140},
                                  {-190,0},{-140,-140},{0,-140},{140,-140}};
            for (int i=0;i<8;i++) {
                const double length=QLineF(QPointF(),ends[i]).length();
                g.advance((i==0 ? length/2 : length)/speed);
                CHECK(QLineF(g.dot,centerPoint+ends[i]).length()<1e-6);
                g.advance(length/speed);
                CHECK(QLineF(g.dot,centerPoint).length()<1e-6);
            }
            g.advance(.01);
            CHECK(QLineF(g.dot,centerPoint+QPointF(speed*.01,0)).length()<1e-6);
        } else {
            g.remaining=0;
            g.advance(.01);
            CHECK(g.remaining>0);
        }
    }
    g.opt.mode=MovingClick;
    g.reset({800,600});
    g.opt.speeds[MovingClick]=1600;
    CHECK(g.bounds()==QRectF(210,160,380,280));
    for (int percent:{20,50,100}) {
        g.opt.range=percent;
        for(int m=0;m<ModeCount;m++) {
            g.opt.mode=m;
            g.reset({800,600});
            for(int i=0;i<2000;i++) {
                if (!regular(m) && i%25==0) g.spawn();
                g.advance(.05);
                CHECK(g.bounds().contains(g.dot));
            }
        }
    }
    // Themes: identical gameplay, centre pixel keeps the hit colour,
    // every painted pixel lies inside markings(), particles decay.
    auto clipOk=[&]{
        auto full=render();
        QImage clipped(g.area,QImage::Format_ARGB32_Premultiplied);
        clipped.fill(Qt::transparent);
        QPainter q(&clipped);
        q.setClipRegion(g.markings());
        g.draw(q);
        if (full==clipped) return true;
        // Qt's raster engine can round antialiased edges by one step when a clip
        // region is active; pixels actually painted outside markings() differ far more.
        for (int y=0;y<full.height();y++) for (int x=0;x<full.width();x++) {
            const QRgb a=full.pixel(x,y), b=clipped.pixel(x,y);
            if (qAbs(qRed(a)-qRed(b))>2 || qAbs(qGreen(a)-qGreen(b))>2
                || qAbs(qBlue(a)-qBlue(b))>2 || qAbs(qAlpha(a)-qAlpha(b))>2) return false;
        }
        return true;
    };
    const auto savedStats=g.stats;
    const Options savedOpt=g.opt;
    for (int th=Classic; th<ThemeCount; th++) {
        g.opt.theme=th;
        g.opt.range=50;
        for (int m=0;m<ModeCount;m++) {
            RoundState ref, alt;
            ref.opt.mode=alt.opt.mode=m;
            alt.opt.theme=th;
            ref.reset({800,600}); alt.reset({800,600});
            alt.dot=ref.dot; alt.heading=ref.heading; alt.remaining=1e9;
            ref.remaining=1e9; alt.direction=ref.direction; alt.travel=ref.travel;
            for (int i=0;i<60;i++) {
                ref.advance(.016); alt.advance(.016);
                CHECK(QLineF(ref.dot,alt.dot).length()<1e-9 && ref.aim==alt.aim);
            }
        }
        g.opt.mode=Flick; g.reset({800,600});
        g.opt.speeds=Options().speeds;
        g.dot={300,260}; g.aim={100,100}; g.advance(.4);
        CHECK(render().pixelColor(QPoint(300,260))==g.opt.color);
        CHECK(clipOk());
        click(Button1,ButtonPress); click(Button1,ButtonRelease);  // miss
        if (th==Classic) CHECK(g.taunt==0 && g.particles.empty());
        else CHECK(g.taunt>0 && !g.particles.empty());
        g.advance(.05);
        CHECK(clipOk());
        g.aim=g.dot; g.advance(.05);
        const int hitsBefore=g.stats[Flick].hits;
        click(Button1,ButtonPress); click(Button1,ButtonRelease);  // hit
        CHECK(g.flash>0 && g.stats[Flick].hits==hitsBefore+1);
        if (th!=Classic) CHECK(g.streak==1 && !g.particles.empty());
        g.advance(.05);
        CHECK(clipOk());
        g.opt.mode=SlowLine; g.reset({800,600}); g.advance(.25);
        g.dot=g.dot.toPoint(); g.aim=g.dot;
        click(Button1,ButtonPress);
        CHECK(g.locked());
        for (int i=0;i<30;i++) { g.aim=g.dot; g.advance(.01); }
        g.dot=g.dot.toPoint(); g.aim=g.dot;
        CHECK(g.locked());
        if (th==Classic) {
            CHECK(render().pixelColor(g.dot.toPoint())==g.hitColor());
        } else {
            // Skin alone: the body must switch to hitColor while locked.
            QImage skinOnly(g.area,QImage::Format_ARGB32_Premultiplied);
            skinOnly.fill(Qt::transparent);
            { QPainter q(&skinOnly); g.drawTarget(q); }
            CHECK(skinOnly.pixelColor(g.dot.toPoint())==g.hitColor());
            const QPointF savedDot=g.dot, savedAim=g.aim;
            const QPointF c0(g.dot.x()-37,g.dot.y()+29);
            g.dot=c0;
            g.aim=c0+QPointF(g.opt.radius*3,0);
            CHECK(!g.locked());
            QImage idle(g.area,QImage::Format_ARGB32_Premultiplied);
            idle.fill(Qt::transparent);
            { QPainter q(&idle); g.drawTarget(q); }
            CHECK(idle.pixelColor(c0.toPoint())==g.opt.color);
            g.dot=savedDot; g.aim=savedAim;
        }
        if (th!=Classic) CHECK(!g.particles.empty());
        CHECK(clipOk());
        click(Button1,ButtonRelease);
        // pop-in ring, scoped cursor and extreme radii stay inside markings()
        for (int rad:{3,40}) {
            g.opt.mode=Flick; g.opt.radius=rad; g.reset({800,600});
            g.dot={400,300}; g.aim={120,120};
            g.advance(.03);
            CHECK(clipOk());
            g.advance(.4);
            g.scoped=true; g.advance(.02);
            CHECK(clipOk());
            g.scoped=false;
            g.aim=g.dot; click(Button1,ButtonPress); click(Button1,ButtonRelease);
            g.advance(.04);
            CHECK(clipOk());
            g.advance(.3);
            click(Button1,ButtonPress); click(Button1,ButtonRelease);
            g.advance(.12);
            if (th!=Classic) CHECK(g.taunt>0);
            CHECK(clipOk());
        }
        g.opt.radius=8;
        if (th!=Classic) {
            g.opt.mode=Flick; g.reset({800,600}); g.advance(.05);
            g.burstAt({400,300}, 200, Puff, 120, Qt::white);
            CHECK(g.particles.size()<=90);
            g.advance(3);
            CHECK(g.particles.empty() && g.taunt==0);
        }
    }
    // Streak feedback: counter, pop banner, gold particles from x3, break bubble on a miss.
    {
        g.stats={}; g.opt=Options(); g.opt.theme=ChickDog; g.opt.mode=Flick; g.reset({800,600});
        for (int i=0;i<3;i++) {
            g.dot=g.aim; click(Button1,ButtonPress); click(Button1,ButtonRelease);
            g.advance(.02);
        }
        CHECK(g.streak==3 && g.streakPop>0);
        bool gold=false;
        for (const auto &q:g.particles) if (q.color==QColor("#ffd34d")) gold=true;
        CHECK(gold);
        g.dot={500,400}; g.aim={120,120}; g.advance(.3);
        CHECK(g.streak==3 && g.streakPop==0);  // banner fades, streak survives until a miss
        const size_t before=g.particles.size();
        click(Button1,ButtonPress); click(Button1,ButtonRelease);
        CHECK(g.streak==0 && g.streakBroken>0 && g.particles.size()>before);
        CHECK(clipOk());
        g.advance(1);
        CHECK(g.streakBroken==0);
        for (int th=1; th<ThemeCount; th++) {
            g.opt.theme=th; g.reset({800,600});
            for (int i=0;i<10;i++) { g.dot=g.aim; click(Button1,ButtonPress); click(Button1,ButtonRelease); g.advance(.02); }
            CHECK(g.streak==10 && g.streakPop>0 && clipOk());
            g.advance(2);
        }
    }
    // Lock cue around the target, sustained-lock rings, paw swipe, result badges.
    for (int th=1; th<ThemeCount; th++) {
        g.opt=Options(); g.opt.theme=th; g.opt.mode=SlowLine; g.opt.speeds[SlowLine]=1;
        g.reset({800,600}); g.spawnAge=5;
        g.dot={400,300}; g.aim=g.dot+QPointF(4,0);
        click(Button1,ButtonPress);
        g.advance(.5); g.dot={400,300}; g.aim=g.dot+QPointF(4,0);
        CHECK(g.locked() && clipOk());
        auto early=render();
        g.advance(4.8); g.dot={400,300}; g.aim=g.dot+QPointF(4,0);
        CHECK(g.lockTime>=5.2 && clipOk());
        if (th!=Sheepdog) CHECK(render()!=early);
        click(Button1,ButtonRelease);
        if (th==CatButterfly) {
            g.opt.mode=Flick; g.reset({800,600}); g.dot={300,300}; g.aim={120,120};
            click(Button1,ButtonPress);
            CHECK(g.swipe==0);
            g.advance(.14);
            CHECK(g.swipe>0 && g.swipe<1 && clipOk());
            g.advance(.3);
            CHECK(g.swipe<0 && clipOk());
            click(Button1,ButtonRelease);
        }
    }
    for (int th=Classic; th<ThemeCount; th++) {
        QImage none=roundBadge(th,0,false).toImage();
        QImage bad=roundBadge(th,30,true).toImage(), ok=roundBadge(th,75,true).toImage(), great=roundBadge(th,95,true).toImage();
        CHECK(!none.isNull() && none.size()==QSize(112,76));
        CHECK(none!=bad && bad!=ok && ok!=great);
    }
    // Practice assists: every flag renders inside markings(), flags are independent.
    for (int th=0; th<ThemeCount; th++) {
        for (int flag=0; flag<8; flag++) {
            g.stats={}; g.opt=Options(); g.opt.theme=th; g.opt.mode=SlowRandom; g.opt.speeds=Options().speeds;
            switch (flag) {
            case 0: g.opt.assistLine=true; break;
            case 1: g.opt.assistEntry=true; break;
            case 2: g.opt.assistTrail=true; break;
            case 3: g.opt.assistScatter=true; break;
            case 4: g.opt.assistSteady=true; break;
            case 5: g.opt.assistLock=true; break;
            case 6: g.opt.assistHeading=true; break;
            default: g.opt.assistHud=true; break;
            }
            g.reset({800,600}); g.spawnAge=5;
            g.dot={300,260}; g.aim={470,340}; g.heading={1,.4}; g.remaining=1e9;
            for (int i=0;i<30;i++) { g.aim+=QPointF(6,-3); g.advance(.016); }
            CHECK(clipOk());
            if (flag==5) {
                click(Button1,ButtonPress);
                for (int i=0;i<10;i++) { g.aim+=QPointF(2,1); g.advance(.016); }
                CHECK(clipOk());
                for (int i=0;i<10;i++) { g.aim=g.dot+QPointF(3,0); g.advance(.016); }
                CHECK(g.locked() && clipOk());
                click(Button1,ButtonRelease);
                g.advance(.3);
                CHECK(clipOk());
            }
        }
    }
    // Guide line: visible until the button is held, and it changes the frame.
    g.stats={}; g.opt=Options(); g.opt.mode=Flick; g.reset({800,600});
    g.spawnAge=5; g.dot={300,260}; g.aim={470,340}; g.advance(.1);
    auto noAid=render();
    g.opt.assistLine=true;
    CHECK(g.guideVisible() && clipOk() && render()!=noAid);
    g.firing=true; CHECK(!g.guideVisible()); g.firing=false;
    // Steady marker appears when the cursor holds still.
    g.opt=Options(); g.opt.assistSteady=true; g.reset({800,600});
    g.dot={700,500}; g.aim={200,200};
    for (int i=0;i<5;i++) g.advance(.02);
    CHECK(render()!=noAid && clipOk());
    {
        auto steadyOn=render();
        g.opt.assistSteady=false;
        CHECK(render()!=steadyOn);
    }
    // Heading arrow only on moving targets.
    g.opt=Options(); g.opt.assistHeading=true; g.opt.mode=SlowLine; g.opt.speeds[SlowLine]=160;
    g.reset({800,600}); g.spawnAge=5; g.dot={400,300}; g.aim={100,100}; g.advance(.1);
    CHECK(g.headingVisible() && clipOk());
    {
        auto headOn=render();
        g.opt.assistHeading=false;
        CHECK(!g.headingVisible() && render()!=headOn);
        g.opt.mode=Flick; g.opt.assistHeading=true; CHECK(!g.headingVisible());
    }
    // First-entry time and pull-back corrections.
    g.stats={}; g.opt=Options(); g.opt.mode=Flick; g.opt.assistEntry=true;
    g.reset({800,600}); g.spawnAge=5;
    g.dot={300,260}; g.aim={100,100}; g.advance(.2);
    g.aim={318,260}; g.advance(.1);
    g.aim={304,260}; g.advance(.05);
    CHECK(g.entryHit && g.entryCorr==0);
    g.aim={340,260}; g.advance(.05);
    g.aim={300,260}; g.advance(.05);
    CHECK(g.entryCorr==1);
    click(Button1,ButtonPress); click(Button1,ButtonRelease);
    CHECK(g.noteTime>0 && g.noteText.startsWith("0.35") && g.noteText.contains("次修正"));
    CHECK(g.stats[Flick].entryN==1 && g.stats[Flick].corrSum==1);
    CHECK(clipOk());
    g.advance(.2); CHECK(clipOk());
    // Shot-placement radar records normalised click offsets.
    g.stats={}; g.opt=Options(); g.opt.mode=Flick; g.opt.assistScatter=true;
    g.reset({800,600}); g.spawnAge=5;
    g.dot={300,260}; g.aim={310,266}; g.advance(.05);
    click(Button1,ButtonPress); click(Button1,ButtonRelease);
    g.dot={300,260}; g.aim={302,261};
    click(Button1,ButtonPress); click(Button1,ButtonRelease);
    CHECK(g.stats[Flick].clicks.size()==2);
    CHECK(std::abs(g.stats[Flick].clicks[0].x()-1.25)<1e-6);
    {
        auto radarA=aimRadar(g.stats[Flick].clicks);
        CHECK(!radarA.isNull() && radarA.size()==QSize(92,92));
        CHECK(radarA.toImage()!=aimRadar({}).toImage());
        CHECK(radarA.toImage()!=aimRadar({{-0.5,0.5}}).toImage());
    }
    // Tracking: hold duration and lost-lock count recorded on release.
    g.stats={}; g.opt=Options(); g.opt.mode=SlowLine; g.opt.assistEntry=true; g.opt.speeds[SlowLine]=0;
    g.reset({800,600}); g.spawnAge=5; g.advance(.02); g.aim=g.dot;
    click(Button1,ButtonPress);
    for (int i=0;i<10;i++) { g.aim=g.dot; g.advance(.02); }
    g.aim=g.dot+QPointF(60,0); for (int i=0;i<10;i++) g.advance(.02);
    for (int i=0;i<10;i++) { g.aim=g.dot; g.advance(.02); }
    click(Button1,ButtonRelease);
    CHECK(g.stats[SlowLine].entryN==1 && g.stats[SlowLine].corrSum>=1);
    CHECK(g.noteTime>0 && g.noteText.contains("断锁"));
    // Crosshair size: scales the classic crosshair and themed cursors (plus the
    // scoped ring) without changing hit-testing; markings cover the scaled size.
    g.stats={}; g.opt=Options(); g.opt.mode=Flick; g.opt.theme=Classic;
    g.reset({800,600}); g.spawnAge=5; g.remaining=1e9;
    g.dot={100,100}; g.aim={400,300}; g.advance(.016);
    g.opt.aimSize=100;
    auto smallAim=render();
    CHECK(smallAim.pixelColor(400,285).alpha()==0 && smallAim.pixelColor(400,294).alpha()>0);
    CHECK(clipOk());
    g.opt.aimSize=200;
    auto bigAim=render();
    CHECK(bigAim.pixelColor(400,285).alpha()>0 && bigAim.pixelColor(400,270).alpha()==0);
    CHECK(bigAim!=smallAim && clipOk());
    g.opt.aimSize=50;
    CHECK(clipOk() && render()!=bigAim);
    click(Button3,ButtonPress);
    CHECK(clipOk());
    g.opt.aimSize=250; CHECK(clipOk());
    click(Button3,ButtonRelease);
    for (int th=ChickDog; th<ThemeCount; th++) {
        g.opt.theme=th; g.opt.aimSize=100; g.dot={100,100}; g.aim={400,300};
        auto smallCur=render();
        CHECK(clipOk());
        g.opt.aimSize=250;
        auto bigCur=render();
        CHECK(bigCur!=smallCur && clipOk());
        auto ink=[&](const QImage &im){
            int n=0;
            for (int y=220;y<380;y++) for (int x=320;x<480;x++)
                if (im.pixelColor(x,y).alpha()>0) n++;
            return n;
        };
        CHECK(ink(bigCur)>ink(smallCur)*2);
        g.opt.aimSize=50;
        CHECK(clipOk());
    }
    g.opt.theme=Classic; g.opt.aimSize=250; g.dot={400,300};
    g.aim=QPointF(400+g.opt.radius+1,300); CHECK(!g.aligned());
    g.aim={400,300}; CHECK(g.aligned());
    g.opt.aimSize=50; CHECK(g.aligned());
    g.stats=savedStats;
    g.opt=savedOpt;
    QTemporaryDir temp;
    CHECK(temp.isValid());
    History history;
    CHECK(history.open(temp.path()));
    RoundState sample;
    CHECK(history.finish(sample));
    sample.stats[Flick]=g.stats[Flick];
    sample.stats[Flick].ended=QDateTime::currentDateTimeUtc();
    CHECK(history.finish(sample) && history.finish(sample));
    sample.opt.mode=SlowLine;
    sample.stats[SlowLine]=g.stats[SlowLine];
    sample.stats[SlowLine].ended=QDateTime::currentDateTimeUtc();
    CHECK(history.finish(sample));
    bool verified=false;
    QTimer::singleShot(0,[&]{
        auto d=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        auto model=d->findChild<QTableView*>()->model();
        verified=model->rowCount()==1 && model->index(0,2).data().toString()=="50.0"
            && !model->index(0,0).data().toString().isEmpty();
        d->findChild<QComboBox*>()->setCurrentIndex(ModeCount);
        verified=verified && model->rowCount()==2 && model->index(1,4).data().toString()=="1 / 2 次";
        d->accept();
    });
    history.show(SlowLine);
    CHECK(verified);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    g.stats={};
    auto &round=g.stats[MovingClick];
    round.shots=4;
    round.hits=3;
    round.ended=QDateTime::currentDateTimeUtc();
    QTimer::singleShot(0,[]{QApplication::activeModalWidget()->close();});
    CHECK(!configure(g,history) && round.played());
    QTimer::singleShot(0,[]{qobject_cast<QDialog*>(QApplication::activeModalWidget())->accept();});
    CHECK(configure(g,history) && round.played());
    QTimer::singleShot(0,[]{
        auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        dialog->findChild<QDoubleSpinBox*>()->setValue(1.35);
        auto combos=dialog->findChildren<QComboBox*>();
        combos.first()->setCurrentIndex(FastLine);
        for (auto box:dialog->findChildren<QSpinBox*>())
            if (box->maximum()==1600) box->setValue(610);
            else if (box->maximum()==100) box->setValue(35);
            else if (box->maximum()==250) box->setValue(160);
            else if (box->maximum()==500) box->setValue(400);
        for (auto c:dialog->findChildren<QCheckBox*>())
            if (c->text()=="连线与偏差" || c->text()=="落点分布") c->setChecked(true);
        combos.first()->setCurrentIndex(SlowRandom);
        combos.at(1)->setCurrentIndex(CatButterfly);
        combos.last()->setCurrentIndex(1);
        dialog->accept();
    });
    CHECK(configure(g,history));
    CHECK(g.opt.theme==CatButterfly);
    CHECK(g.opt.assistLine && g.opt.assistScatter && !g.opt.assistTrail && g.opt.trailTime==.4);
    CHECK(g.opt.aimSize==160);
    {
        bool badgeShown=false;
        QTimer::singleShot(0,[&]{
            auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            for (auto l:dialog->findChildren<QLabel*>())
                if (!l->property("pixmap").value<QPixmap>().isNull()) badgeShown=true;
            dialog->accept();
        });
        CHECK(configure(g,history) && badgeShown);
        CHECK(g.opt.theme==CatButterfly);
    }
    CHECK(!round.played());
    auto &next=g.stats[SlowRandom];
    next.held=10;
    next.onTarget=9;
    next.ended=QDateTime::currentDateTimeUtc();
    QTimer::singleShot(0,[]{
        auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        for (auto b:dialog->findChildren<QPushButton*>())
            if (b->text()=="结算本轮") b->click();
        dialog->accept();
    });
    CHECK(configure(g,history) && !next.played());
    auto db=QSqlDatabase::database();
    db.close();
    CHECK(db.open());
    QSqlQuery check("SELECT mode,points,span FROM rounds ORDER BY id DESC");
    CHECK(check.next() && check.value(0)==names[SlowRandom] && check.value(1).toDouble()==90 && check.value(2).toInt()==35);
    CHECK(check.next() && check.value(0)==names[MovingClick] && check.value(1).toDouble()==75 && check.value(2).toInt()==100);
    CHECK(check.next() && check.next() && !check.next());
    // Score trend chart: one line per mode, updates with the mode filter.
    {
        ScoreChart empty;
        CHECK(empty.pointCount()==0 && empty.seriesCount()==0);
        empty.resize(400,220);
        CHECK(!empty.grab().toImage().isNull());
        sample.stats[SlowLine]={}; sample.stats[SlowLine].held=10; sample.stats[SlowLine].onTarget=8;
        sample.stats[SlowLine].ended=QDateTime::currentDateTimeUtc(); CHECK(history.finish(sample));
        sample.stats[SlowLine]={}; sample.stats[SlowLine].held=10; sample.stats[SlowLine].onTarget=9;
        sample.stats[SlowLine].ended=QDateTime::currentDateTimeUtc(); CHECK(history.finish(sample));
        bool chartOk=false;
        QTimer::singleShot(0,[&]{
            auto d=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            auto chart=dynamic_cast<ScoreChart*>(d->findChild<QWidget*>("scoreChart"));
            auto model=d->findChild<QTableView*>()->model();
            if (!chart) { d->accept(); return; }
            const bool perMode = model->rowCount()==3 && chart->seriesCount()==1 && chart->pointCount()==3;
            const QImage imgMode=chart->grab().toImage();
            d->findChild<QComboBox*>()->setCurrentIndex(ModeCount);
            const bool all = model->rowCount()==6 && chart->seriesCount()==4 && chart->pointCount()==6;
            const QImage imgAll=chart->grab().toImage();
            chartOk = perMode && all && !imgMode.isNull() && imgMode!=imgAll;
            d->accept();
        });
        history.show(SlowLine);
        CHECK(chartOk);
    }
    Options saved;
    saved.load();
    CHECK(saved.range==35);
    CHECK(saved.gain==1.35 && saved.color==QColor("#36f9ac") && saved.speeds[MovingClick]==1600 && saved.mode==SlowRandom && saved.speeds[FastLine]==610 && saved.speeds[SlowRandom]==160 && saved.theme==CatButterfly
          && saved.assistLine && saved.assistScatter && !saved.assistHud && saved.trailTime==.4
          && saved.aimSize==160);
    qInfo()<<"PASS";
    return 0;
}

int main(int argc,char **argv) {
    QApplication::setAttribute(Qt::AA_DisableHighDpiScaling);
    QApplication app(argc,argv);
    app.setOrganizationName("DotAim");
    app.setApplicationName("DotAim");
    if (app.arguments().contains("--test")) return test();
    History history;
    if (!history.open(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))) {
        QMessageBox::warning(nullptr,"无法打开训练记录",history.lastError());
        return 1;
    }
    if (app.arguments().contains("--history")) {
        history.show(ModeCount);
        return 0;
    }
    if (app.platformName()!="xcb" || qgetenv("XDG_SESSION_TYPE")=="wayland") {
        QMessageBox::warning(nullptr,"Dot Aim","请在 X11 桌面会话下运行。");
        return 1;
    }
    std::unique_ptr<Display,decltype(&XCloseDisplay)> d(XOpenDisplay(nullptr),XCloseDisplay);
    if (!d) return 1;
    std::signal(SIGINT,stop);
    std::signal(SIGTERM,stop);
    RoundState game;
    game.opt.load();
    bool setup=app.arguments().contains("--settings");
    int status=0;
    while (!interrupted) {
        if (setup && !configure(game,history)) break;
        Overlay overlay(d.get(),game);
        overlay.start();
        app.exec();
        game.stats[game.opt.mode].ended=QDateTime::currentDateTimeUtc();
        if (!overlay.failure.isEmpty()) {
            status=1;
            QMessageBox::warning(nullptr,"Dot Aim",overlay.failure);
            break;
        }
        setup=overlay.settings;
        if (!setup) break;
    }
    while (!history.finish(game)) {
        if (QMessageBox::warning(nullptr,"训练记录未保存",history.lastError(),
            QMessageBox::Retry|QMessageBox::Discard,QMessageBox::Retry)==QMessageBox::Discard) return 1;
    }
    return status;
}
