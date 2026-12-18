#pragma once
#include <QtSql>

inline QColor modeColor(int m) {
    static const QColor cols[] = {QColor("#65e5ca"), QColor("#ffc84a"), QColor("#ff8f5a"),
                                  QColor("#c792ff"), QColor("#ff6b8a"), QColor("#35baff")};
    return cols[((m % 6) + 6) % 6];
}

// Score trend line chart for the history dialog: one line per mode, x = round order.
class ScoreChart : public QWidget {
public:
    struct Series { QString name; QColor color; QVector<QPointF> pts; };
private:
    QVector<Series> series;
    int total = 0;
    QString x0, x1;
public:
    explicit ScoreChart(QWidget *parent=nullptr) : QWidget(parent) {
        setObjectName("scoreChart");
        setMinimumHeight(220);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void setData(QVector<Series> s, int n, const QString &first, const QString &last) {
        series=std::move(s); total=n; x0=first; x1=last; update();
    }
    int pointCount() const { int n=0; for (const auto &s:series) n+=s.pts.size(); return n; }
    int seriesCount() const { return int(series.size()); }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF frame=QRectF(rect()).adjusted(.5,.5,-.5,-.5);
        p.setPen(QPen(QColor("#2c3948"),1));
        p.setBrush(QColor("#10151d"));
        p.drawRoundedRect(frame, 8, 8);
        QFont f=p.font(); f.setPixelSize(11); p.setFont(f);
        if (total<=0 || pointCount()==0) {
            p.setPen(QColor("#7f93a8"));
            p.drawText(frame, Qt::AlignCenter, "暂无记录");
            return;
        }
        const double L=44, R=18, T=32, B=26;
        const QRectF plot(L, T, qMax(10., width()-L-R), qMax(10., height()-T-B));
        for (int v=0; v<=100; v+=25) {
            const double y=plot.bottom()-plot.height()*v/100.;
            p.setPen(QPen(QColor(v==0?"#3a4a5c":"#232e3c"), 1, v==0?Qt::SolidLine:Qt::DashLine));
            p.drawLine(QPointF(plot.left(),y), QPointF(plot.right(),y));
            p.setPen(QColor("#8fa3b8"));
            p.drawText(QRectF(0,y-8,L-8,16), Qt::AlignRight|Qt::AlignVCenter, QString::number(v));
        }
        auto xAt=[&](double i){ return total<=1 ? plot.center().x() : plot.left()+plot.width()*i/(total-1); };
        auto yAt=[&](double v){ return plot.bottom()-plot.height()*qBound(0.,v,100.)/100.; };
        // Legend along the top-left; round count at top-right.
        double lx=16;
        for (const auto &s:series) {
            p.setPen(QPen(s.color, 2.4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(lx, 17), QPointF(lx+16, 17));
            p.setPen(QColor("#dbe7f3"));
            const int tw=p.fontMetrics().horizontalAdvance(s.name);
            p.drawText(QRectF(lx+21, 8, tw+4, 18), Qt::AlignLeft|Qt::AlignVCenter, s.name);
            lx+=21+tw+18;
        }
        p.setPen(QColor("#7f93a8"));
        p.drawText(QRectF(width()-150, 8, 134, 18), Qt::AlignRight|Qt::AlignVCenter,
                   QString("最近 %1 轮").arg(total));
        // Dashed average line when a single mode is selected.
        if (series.size()==1 && series[0].pts.size()>=2) {
            double sum=0; for (const auto &pt:series[0].pts) sum+=pt.y();
            const double avg=sum/series[0].pts.size();
            QColor c=series[0].color; c.setAlpha(150);
            p.setPen(QPen(c, 1.2, Qt::DashLine));
            p.drawLine(QPointF(plot.left(), yAt(avg)), QPointF(plot.right(), yAt(avg)));
            p.drawText(QRectF(plot.right()-100, yAt(avg)-17, 98, 15), Qt::AlignRight|Qt::AlignVCenter,
                       QString("平均 %1").arg(avg,0,'f',1));
        }
        for (const auto &s:series) {
            QPolygonF poly;
            for (const QPointF &pt : s.pts) poly << QPointF(xAt(pt.x()), yAt(pt.y()));
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(s.color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            if (poly.size()>=2) p.drawPolyline(poly);
            for (int i=0;i<poly.size();i++) {
                const bool latest=i==poly.size()-1;
                p.setPen(QPen(QColor("#10151d"), 1.4));
                p.setBrush(s.color);
                p.drawEllipse(poly[i], latest?4.4:3.0, latest?4.4:3.0);
            }
            if (!poly.isEmpty()) {
                const QPointF last=poly.back();
                const bool left=last.x()>plot.right()-44;
                p.setPen(QColor("#eef6ff"));
                p.drawText(QRectF(left?last.x()-54:last.x()+8, last.y()-18, 46, 14),
                           (left?Qt::AlignRight:Qt::AlignLeft)|Qt::AlignVCenter,
                           QString::number(s.pts.back().y(),'f',1));
            }
        }
        p.setPen(QColor("#7f93a8"));
        if (!x0.isEmpty()) {
            if (x0==x1) p.drawText(QRectF(plot.left(), plot.bottom()+4, plot.width(), 16),
                                   Qt::AlignHCenter|Qt::AlignVCenter, x0);
            else {
                p.drawText(QRectF(plot.left(), plot.bottom()+4, plot.width()/2, 16),
                           Qt::AlignLeft|Qt::AlignVCenter, x0);
                p.drawText(QRectF(plot.center().x(), plot.bottom()+4, plot.width()/2, 16),
                           Qt::AlignRight|Qt::AlignVCenter, x1);
            }
        }
    }
};

class History {
    QSqlDatabase db=QSqlDatabase::addDatabase("QSQLITE");
    QString error;
public:
    bool open(const QString &dir) {
        if (!QDir().mkpath(dir)) {
            error="无法创建目录 "+dir;
            return false;
        }
        db.setDatabaseName(dir+"/history.sqlite");
        if (!db.open()) {
            error=db.lastError().text();
            return false;
        }
        QSqlQuery q(db);
        if (!q.exec("CREATE TABLE IF NOT EXISTS rounds (id INTEGER PRIMARY KEY, "
                    "ended TEXT, mode TEXT, points REAL, seconds REAL, hits INTEGER, "
                    "shots INTEGER, on_target REAL, held REAL, speed INTEGER, "
                    "radius INTEGER, span INTEGER, gain REAL)")) {
            error=q.lastError().text();
            return false;
        }
        return true;
    }
    QString lastError() const { return error; }

    bool finish(RoundState &g) {
        const auto &o=g.opt;
        auto &st=g.stats[o.mode];
        if (!st.played()) return true;
        QSqlQuery q(db);
        q.prepare("INSERT INTO rounds (ended,mode,points,seconds,hits,shots,on_target,"
                  "held,speed,radius,span,gain) VALUES (?,?,?,?,?,?,?,?,?,?,?,?)");
        q.addBindValue(st.ended.toUTC().toString(Qt::ISODateWithMs));
        q.addBindValue(names[o.mode]);
        q.addBindValue(st.points());
        q.addBindValue(st.seconds);
        q.addBindValue(st.hits);
        q.addBindValue(st.shots);
        q.addBindValue(st.onTarget);
        q.addBindValue(st.held);
        q.addBindValue(o.speeds[o.mode]);
        q.addBindValue(o.radius);
        q.addBindValue(o.range);
        q.addBindValue(o.gain);
        if (!q.exec()) {
            error=q.lastError().text();
            return false;
        }
        st={};
        return true;
    }

    void show(int mode, QWidget *parent=nullptr) {
        QDialog dialog(parent);
        dialog.setWindowTitle("Dot Aim · 训练记录");
        dialog.resize(900,560);
        dialog.setStyleSheet(R"(
            QDialog, QTableView {background:#171d26; color:#ebf3ff}
            QLabel {color:#bcefe6; font-size:14px}
            QComboBox,QHeaderView::section {background:#293341; color:white; border:0; padding:8px}
            QTableView {selection-background-color:#355969; border:0}
        )");
        QVBoxLayout layout(&dialog);
        layout.setContentsMargins(18,18,18,18);
        QHBoxLayout top;
        QComboBox filter;
        filter.addItems(names);
        filter.addItem("全部模式");
        filter.setCurrentIndex(mode);
        QLabel summary;
        top.addWidget(&filter);
        top.addStretch();
        top.addWidget(&summary);
        layout.addLayout(&top);
        QSqlQueryModel model;
        ScoreChart chart;
        QTableView table;
        table.setModel(&model);
        table.setSelectionBehavior(QAbstractItemView::SelectRows);
        table.setSelectionMode(QAbstractItemView::SingleSelection);
        table.verticalHeader()->hide();
        table.setShowGrid(false);
        layout.addWidget(&chart, 2);
        layout.addWidget(&table, 3);
        layout.addWidget(new QLabel("满分 100 分　定位按命中率计分，跟踪按跟准率计分。建议比较同模式、同参数的成绩。"));
        auto refresh=[&](int index){
            QString where=index==ModeCount?"":" WHERE mode=?";
            auto query=[&](QString sql){
                QSqlQuery q(db);
                q.prepare(sql);
                if (index!=ModeCount) q.addBindValue(names[index]);
                q.exec();
                return q;
            };
            auto totals=query("SELECT COUNT(*), AVG(points), MAX(points) FROM rounds"+where);
            if (!totals.next()) {summary.setText(totals.lastError().text()); return;}
            int count=totals.value(0).toInt();
            summary.setText(count?QString("%1 轮　平均 %2 分　最高 %3 分")
                .arg(count).arg(totals.value(1).toDouble(),0,'f',1).arg(totals.value(2).toDouble(),0,'f',1)
                :"暂无记录，完成训练后自动保存");
            model.setQuery(query("SELECT datetime(ended,'localtime'),mode,printf('%.1f',points),"
                 "printf('%.2f',seconds),CASE WHEN shots>0 THEN printf('%d / %d 次',hits,shots) "
                 "ELSE printf('%.2f / %.2f 秒',on_target,held) END,speed,radius,span||'%',"
                 "printf('%.2f',gain) FROM rounds"+where+" ORDER BY id DESC"));
            if (model.lastError().isValid()) summary.setText(model.lastError().text());
            QStringList labels={"结束时间","模式","得分","时长 (秒)","命中 / 总量","速度","半径","范围","灵敏度"};
            for(int i=0;i<labels.size();i++) model.setHeaderData(i,Qt::Horizontal,labels[i]);
            table.resizeColumnsToContents();
            table.horizontalHeader()->setStretchLastSection(true);
            // Trend chart: recent rounds in chronological order; one line per mode.
            struct Row { int mode; double points; QDateTime ended; };
            QVector<Row> rows;
            {
                QSqlQuery q(db);
                q.prepare(index==ModeCount
                    ? "SELECT mode,points,ended FROM rounds ORDER BY id ASC"
                    : "SELECT mode,points,ended FROM rounds WHERE mode=? ORDER BY id ASC");
                if (index!=ModeCount) q.addBindValue(names[index]);
                if (q.exec()) while (q.next()) {
                    const int mi=index==ModeCount ? names.indexOf(q.value(0).toString()) : index;
                    if (mi>=0) rows.push_back({mi, q.value(1).toDouble(),
                        QDateTime::fromString(q.value(2).toString(), Qt::ISODateWithMs)});
                }
            }
            const int maxPts=60;
            if (index==ModeCount) {
                QHash<int,int> seen;
                QVector<Row> keep;
                for (int i=rows.size()-1;i>=0;i--)
                    if (seen[rows[i].mode]++<maxPts) keep.push_back(rows[i]);
                std::reverse(keep.begin(), keep.end());
                rows=keep;
            } else if (rows.size()>maxPts) rows=rows.mid(rows.size()-maxPts);
            QVector<ScoreChart::Series> chartSeries;
            for (int m=0;m<ModeCount;m++) {
                ScoreChart::Series s{names[m], modeColor(m), {}};
                for (int i=0;i<rows.size();i++)
                    if (rows[i].mode==m) s.pts.push_back(QPointF(i, rows[i].points));
                if (!s.pts.isEmpty()) chartSeries.push_back(s);
            }
            auto stamp=[&](int i){
                return rows[i].ended.toLocalTime().toString("MM-dd HH:mm");
            };
            chart.setData(chartSeries, rows.size(),
                          rows.isEmpty()?QString():stamp(0),
                          rows.isEmpty()?QString():stamp(rows.size()-1));
        };
        QObject::connect(&filter,QOverload<int>::of(&QComboBox::currentIndexChanged),refresh);
        refresh(mode);
        dialog.exec();
    }
};
