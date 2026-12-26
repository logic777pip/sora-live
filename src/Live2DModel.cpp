#include "Live2DModel.h"

#include "Moc.hpp"
#include "BinaryReader.hpp"
#include "Id.hpp"
#include "PhysicsHair.hpp"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <cstdio>

using Live2D::V2::BinaryReader;
using Live2D::V2::Id;
using Live2D::V2::Moc;
using Live2D::V2::PhysicsHair;
using Live2D::V2::PhysicsSrcType;
using Live2D::V2::PhysicsTargetType;
using Live2D::V2::SRC_TO_G_ANGLE;
using Live2D::V2::SRC_TO_X;
using Live2D::V2::SRC_TO_Y;
using Live2D::V2::TARGET_FROM_ANGLE;
using Live2D::V2::TARGET_FROM_ANGLE_V;

namespace {

// Cubism 2.1 参数是角度 / 开合量，命名沿用 PARAM_ 前缀
const char* kAngleX = "PARAM_ANGLE_X";
const char* kAngleY = "PARAM_ANGLE_Y";
const char* kEyeBallX = "PARAM_EYE_BALL_X";
const char* kEyeBallY = "PARAM_EYE_BALL_Y";
const char* kEyeLOpen = "PARAM_EYE_L_OPEN";
const char* kEyeROpen = "PARAM_EYE_R_OPEN";
const char* kBodyX = "PARAM_BODY_ANGLE_X";
const char* kBodyY = "PARAM_BODY_ANGLE_Y";
const char* kBreath = "PARAM_BREATH";
const char* kMouthOpenY = "PARAM_MOUTH_OPEN_Y";

// 把纹理三角形映射到屏幕三角形的仿射变换
bool affineFromTriangles(const QPointF& s0, const QPointF& s1, const QPointF& s2,
                         const QPointF& t0, const QPointF& t1, const QPointF& t2, QTransform& out)
{
    const double du1 = t1.x() - t0.x(), dv1 = t1.y() - t0.y();
    const double du2 = t2.x() - t0.x(), dv2 = t2.y() - t0.y();
    const double det = du1 * dv2 - du2 * dv1;
    if (std::fabs(det) < 1e-12)
        return false;
    const double dx1 = s1.x() - s0.x(), dy1 = s1.y() - s0.y();
    const double dx2 = s2.x() - s0.x(), dy2 = s2.y() - s0.y();
    const double a = (dx1 * dv2 - dx2 * dv1) / det;
    const double c = (du1 * dx2 - du2 * dx1) / det;
    const double b = (dy1 * dv2 - dy2 * dv1) / det;
    const double dd = (du1 * dy2 - du2 * dy1) / det;
    const double e = s0.x() - a * t0.x() - c * t0.y();
    const double f = s0.y() - b * t0.x() - dd * t0.y();
    out = QTransform(a, b, c, dd, e, f);
    return true;
}

QString resolveExisting(const QString& dir, const QString& rel)
{
    if (rel.isEmpty())
        return QString();
    const QString p = QDir(dir).filePath(rel);
    if (QFileInfo::exists(p))
        return p;
    return QString();
}

}  // namespace

struct Live2DModel::Impl {
    Id::IdPool idPool;
    std::unique_ptr<Moc> moc;
    QVector<QImage> textures;
    QString baseDir;
    QString error;

    // hit areas: 名称 -> drawable id
    QVector<QPair<QString, int>> hitAreas;

    // 参数索引缓存
    QHash<QString, int> paramIndex;

    // ---- 物理：Cubism 2.1 的 physics_hair 链（每根头发/裙摆一条）----
    // 不用 Live2D::V2::Physics 是因为它的 Load() 依赖 nlohmann/json，
    // 而 physics 文件本身我们已在 Qt 侧解析。
    std::vector<std::unique_ptr<PhysicsHair>> physics;
    std::vector<QString> physicsLabels;
    long long physElapsedMs = 0;   // 物理积分用的绝对时间（ms）
    double physAccMs = 0.0;        // 距下一次固定步进的累计时间

    struct Curve {
        int index = -1;
        QVector<float> values;
    };
    struct Motion {
        QString group;
        QString file;
        float fps = 30.0f;
        float fadeIn = 500.0f;
        float fadeOut = 500.0f;
        QVector<Curve> curves;
        double duration = 0.0;  // 秒
    };
    QVector<Motion> motions;
    QHash<QString, QVector<int>> groups;
    int current = -1;
    double motionTime = 0.0;
    bool loop = false;

    // 空闲动画状态
    double blinkCountdown = 2.5;
    double blinkElapsed = -1.0;
    float gazeX = 0, gazeY = 0;
    float mouth = 0;
    double breathPhase = 0;

    int idx(const QString& id)
    {
        auto it = paramIndex.find(id);
        if (it != paramIndex.end())
            return it.value();
        const int i = moc ? moc->GetParamIndex(id.toStdString()) : -1;
        paramIndex.insert(id, i);
        return i;
    }

    void setParam(const QString& id, float v, float w = 1.0f)
    {
        const int i = idx(id);
        if (i >= 0)
            moc->SetParamValue(i, v, w);
    }

    void resetParams()
    {
        const size_t n = moc->mParamValues.size();
        for (size_t i = 0; i < n; ++i)
            moc->mParamValues[i] = moc->mParamDefaultValues[i];
    }

    bool loadMoc(const QString& mocPath);
    bool loadMotion(const QString& group, const QString& rel, float fadeIn, float fadeOut);
    bool loadPhysics(const QString& rel);
};

Live2DModel::Live2DModel() : d(new Impl) {}

Live2DModel::~Live2DModel() = default;

bool Live2DModel::isLoaded() const { return d && d->moc; }

QString Live2DModel::lastError() const { return d ? d->error : QString(); }

QSizeF Live2DModel::canvasSize() const
{
    if (!d || !d->moc)
        return QSizeF();
    return QSizeF(d->moc->GetCanvasWidth(), d->moc->GetCanvasHeight());
}

QStringList Live2DModel::motionGroups() const
{
    if (!d)
        return {};
    return d->groups.keys();
}

bool Live2DModel::load(const QString& configPath)
{
    d->error.clear();
    QString cfg = configPath;
    QFileInfo fi(cfg);
    if (fi.isDir()) {
        // 目录：优先标准命名，其次任意 *.model3.json / *.model.json
        const QDir dir(cfg);
        const QStringList cands = dir.entryList({"*.model3.json", "*.model.json"}, QDir::Files,
                                                QDir::Name);
        if (cands.isEmpty()) {
            d->error = QStringLiteral("目录内没有 model3.json / model.json");
            return false;
        }
        cfg = dir.filePath(cands.first());
        fi = QFileInfo(cfg);
    }
    if (!fi.exists()) {
        d->error = QStringLiteral("配置文件不存在: %1").arg(cfg);
        return false;
    }

    QFile f(cfg);
    if (!f.open(QIODevice::ReadOnly)) {
        d->error = QStringLiteral("无法读取配置: %1").arg(cfg);
        return false;
    }
    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &perr);
    f.close();
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        d->error = QStringLiteral("配置 JSON 解析失败: %1").arg(perr.errorString());
        return false;
    }
    const QJsonObject root = doc.object();
    d->baseDir = fi.absolutePath();

    // ---- moc ----
    const QString mocRel = root.value("model").toString();
    if (mocRel.isEmpty()) {
        d->error = QStringLiteral("配置缺少 model 字段");
        return false;
    }
    if (!d->loadMoc(QDir(d->baseDir).filePath(mocRel)))
        return false;

    // ---- 纹理：兼容 ["a.png"] 与 {"$values":["a.png"]} ----
    QJsonArray texArr = root.value("textures").toArray();
    if (texArr.isEmpty() && root.value("textures").isObject())
        texArr = root.value("textures").toObject().value("$values").toArray();
    for (int i = 0; i < texArr.size(); ++i) {
        const QString path = resolveExisting(d->baseDir, texArr.at(i).toString());
        QImage img;
        if (!path.isEmpty())
            img.load(path);
        if (img.isNull()) {
            qWarning("Live2D: 纹理 %d 加载失败 (%s)", i, qPrintable(texArr.at(i).toString()));
            d->textures.append(QImage());
            continue;
        }
        if (img.format() != QImage::Format_ARGB32_Premultiplied)
            img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        d->textures.append(img);
    }
    if (d->textures.isEmpty()) {
        d->error = QStringLiteral("没有任何纹理");
        return false;
    }

    // ---- 动作：兼容 {group:[{file,fadeInTime}]} 与 {group:{$values:[{file}]}} ----
    const QJsonObject motions = root.value("motions").toObject();
    for (auto it = motions.begin(); it != motions.end(); ++it) {
        QJsonArray arr = it.value().toArray();
        if (arr.isEmpty() && it.value().isObject())
            arr = it.value().toObject().value("$values").toArray();
        for (const QJsonValue& mv : arr) {
            const QJsonObject mo = mv.toObject();
            const QString file = mo.value("file").toString();
            if (file.isEmpty())
                continue;
            float fadeIn = float(mo.value("fadeInTime").toDouble(0.5) * 1000.0);
            float fadeOut = float(mo.value("fadeOutTime").toDouble(0.5) * 1000.0);
            if (!mo.contains("fadeInTime")) {
                fadeIn = 500.0f;
                fadeOut = 500.0f;
            }
            d->loadMotion(it.key(), file, fadeIn, fadeOut);
        }
    }

    // ---- 命中区域：D_REF.HEAD 这类 drawable id ----
    QJsonArray hits = root.value("hit_areas").toArray();
    if (hits.isEmpty() && root.value("hit_areas").isObject())
        hits = root.value("hit_areas").toObject().value("$values").toArray();
    for (const QJsonValue& hv : hits) {
        const QJsonObject ho = hv.toObject();
        const QString name = ho.value("name").toString();
        const QString id = ho.value("id").toString();
        if (name.isEmpty() || id.isEmpty())
            continue;
        const int di = d->moc->GetDrawableIndex(id.toStdString());
        if (di >= 0)
            d->hitAreas.append({name, di});
    }

    // ---- 物理 ----
    // Live2DViewerEX 用 "physics"，标准 Cubism 3 清单用 "Physics"
    QString physRel = root.value("physics").toString();
    if (physRel.isEmpty())
        physRel = root.value("Physics").toString();
    if (!physRel.isEmpty())
        d->loadPhysics(physRel);

    qInfo("Live2D: 已加载 %s  canvas=%dx%d  纹理=%d  动作组=%d  命中区=%d  物理链=%d",
          qPrintable(QFileInfo(cfg).fileName()), d->moc->GetCanvasWidth(),
          d->moc->GetCanvasHeight(), d->textures.size(), d->groups.size(), d->hitAreas.size(),
          int(d->physics.size()));
    for (auto it = d->groups.constBegin(); it != d->groups.constEnd(); ++it) {
        for (int mi : it.value()) {
            const auto& mo = d->motions.at(mi);
            qInfo("  motion %-10s %-42s 曲线=%d 帧数=%d 时长=%.2fs fps=%.0f", qPrintable(it.key()),
                  qPrintable(mo.file), int(mo.curves.size()),
                  mo.curves.isEmpty() ? 0 : int(mo.curves.first().values.size()), mo.duration,
                  mo.fps);
        }
    }
    return true;
}

bool Live2DModel::Impl::loadMoc(const QString& mocPath)
{
    QFile f(mocPath);
    if (!f.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("无法读取 moc: %1").arg(mocPath);
        return false;
    }
    const QByteArray raw = f.readAll();
    f.close();
    if (raw.size() < 16) {
        error = QStringLiteral("moc 文件过小: %1").arg(mocPath);
        return false;
    }
    if (raw.startsWith("moc3")) {
        error = QStringLiteral("这是 Cubism 3 的 moc3，本运行时只处理 2.1 的 .moc");
        return false;
    }
    std::vector<uint8_t> buf(raw.begin(), raw.end());
    BinaryReader br(std::move(buf), idPool);
    br.ReadByte();
    br.ReadByte();
    br.ReadByte();
    br.SetFormatVersion(br.ReadByte());
    Moc* m = static_cast<Moc*>(br.ReadObjectRaw());
    if (!m) {
        error = QStringLiteral("moc 解析失败: %1").arg(mocPath);
        return false;
    }
    m->Init();
    moc.reset(m);
    paramIndex.clear();
    return true;
}

bool Live2DModel::Impl::loadMotion(const QString& group, const QString& rel, float fadeIn,
                                   float fadeOut)
{
    const QString path = resolveExisting(baseDir, rel);
    if (path.isEmpty())
        return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QString text = QString::fromUtf8(f.readAll());
    f.close();

    Impl::Motion m;
    m.group = group;
    m.file = rel;
    m.fadeIn = fadeIn;
    m.fadeOut = fadeOut;

    QStringList lines = text.split('\n');
    for (const QString& rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        if (line.startsWith('$')) {
            // $fps=30 / $fadein=500
            const int eq = line.indexOf('=');
            if (eq < 0)
                continue;
            const QString key = line.mid(1, eq - 1).trimmed().toLower();
            const QString val = line.mid(eq + 1).trimmed();
            if (key == "fps")
                m.fps = std::max(1.0f, val.toFloat());
            else if (key == "fadein" && fadeIn <= 0)
                m.fadeIn = val.toFloat();
            else if (key == "fadeout" && fadeOut <= 0)
                m.fadeOut = val.toFloat();
            continue;
        }
        // PARAM_X=v0,v1,...
        const int eq = line.indexOf('=');
        if (eq <= 0)
            continue;
        const QString id = line.left(eq).trimmed();
        const int pi = idx(id);
        if (pi < 0)
            continue;
        const QStringList vals = line.mid(eq + 1).split(',', Qt::SkipEmptyParts);
        Impl::Curve c;
        c.index = pi;
        c.values.reserve(vals.size());
        for (const QString& v : vals) {
            bool ok = false;
            const float fv = v.trimmed().toFloat(&ok);
            c.values.append(ok ? fv : 0.0f);
        }
        if (c.values.size() >= 2)
            m.curves.append(c);
    }

    int maxLen = 0;
    for (const auto& c : m.curves)
        maxLen = std::max(maxLen, int(c.values.size()));
    if (maxLen < 2)
        return false;
    m.duration = double(maxLen - 1) / m.fps;

    groups[group].append(motions.size());
    motions.append(m);
    return true;
}

bool Live2DModel::Impl::loadPhysics(const QString& rel)
{
    const QString path = resolveExisting(baseDir, rel);
    if (path.isEmpty()) {
        qWarning("Live2D: 物理配置不存在 (%s)", qPrintable(rel));
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &perr);
    f.close();
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        qWarning("Live2D: 物理 JSON 解析失败 (%s)", qPrintable(perr.errorString()));
        return false;
    }

    const QJsonArray hairs = doc.object().value("physics_hair").toArray();
    for (const QJsonValue& hv : hairs) {
        const QJsonObject ho = hv.toObject();
        const QJsonObject setup = ho.value("setup").toObject();
        auto hair = std::make_unique<PhysicsHair>();

        // Cubism 2.1 的「长度」用的是 setup 的键数，不是 setup.length
        // （与官方 2.1 SDK 行为一致，3 个键 → length = 3）
        const int keyCount = int(setup.size());
        hair->Setup(float(keyCount > 0 ? keyCount : 3),
                    float(setup.value("regist").toDouble(0.5)),  // 2.1 的拼写就是 regist
                    float(setup.value("mass").toDouble(0.1)));

        int srcOk = 0;
        for (const QJsonValue& sv : ho.value("src").toArray()) {
            const QJsonObject so = sv.toObject();
            const QString pt = so.value("ptype").toString().toLower();
            PhysicsSrcType t;
            if (pt == QLatin1String("x"))
                t = SRC_TO_X;
            else if (pt == QLatin1String("y"))
                t = SRC_TO_Y;
            else if (pt == QLatin1String("angle"))
                t = SRC_TO_G_ANGLE;
            else
                continue;
            const QString id = so.value("id").toString();
            if (idx(id) < 0)
                continue;   // 源参数不在模型里，跳过（否则白发一条链）
            hair->AddSrcParam(t, idPool.Resolve(id.toStdString()),
                              float(so.value("scale").toDouble(1.0)),
                              float(so.value("weight").toDouble(1.0)));
            ++srcOk;
        }

        int tgtOk = 0;
        for (const QJsonValue& tv : ho.value("targets").toArray()) {
            const QJsonObject to = tv.toObject();
            const QString pt = to.value("ptype").toString().toLower();
            PhysicsTargetType t;
            if (pt == QLatin1String("angle"))
                t = TARGET_FROM_ANGLE;
            else if (pt == QLatin1String("angle_v"))
                t = TARGET_FROM_ANGLE_V;
            else
                continue;
            const QString id = to.value("id").toString();
            if (idx(id) < 0) {
                qWarning("Live2D: 物理目标参数 %s 不在模型里，物理链失效", qPrintable(id));
                continue;
            }
            hair->AddTargetParam(t, idPool.Resolve(id.toStdString()),
                                 float(to.value("scale").toDouble(1.0)),
                                 float(to.value("weight").toDouble(1.0)));
            ++tgtOk;
        }

        if (srcOk == 0 || tgtOk == 0)
            continue;
        physicsLabels.push_back(ho.value("label").toString());
        physics.push_back(std::move(hair));
    }

    QStringList names;
    for (const QString& l : physicsLabels)
        names << (l.isEmpty() ? QStringLiteral("(unnamed)") : l);
    qInfo("Live2D: 物理 %d 条链 — %s", int(physics.size()), qPrintable(names.join(", ")));
    return !physics.empty();
}

bool Live2DModel::playMotion(const QString& group, bool loop)
{
    if (!d->groups.contains(group))
        return false;
    const auto& list = d->groups.value(group);
    if (list.isEmpty())
        return false;
    d->current = list.at(QRandomGenerator::global()->bounded(list.size()));
    d->motionTime = 0.0;
    d->loop = loop;
    return true;
}

void Live2DModel::stopMotion()
{
    d->current = -1;
    d->motionTime = 0.0;
}

bool Live2DModel::isPlayingMotion() const { return d && d->current >= 0; }

void Live2DModel::setGaze(const QPointF& norm)
{
    d->gazeX = float(qBound(-1.0, norm.x(), 1.0));
    d->gazeY = float(qBound(-1.0, norm.y(), 1.0));
}

void Live2DModel::setMouthOpen(double v) { d->mouth = float(qBound(0.0, v, 1.0)); }

void Live2DModel::update(double dt, double nowSec)
{
    if (!d->moc)
        return;
    dt = qBound(0.0, dt, 0.1);

    // 自检：SORALIVE_L2D_SWEEP=1 时让视线自动左右扫动，
    // 用来确认物理的头发滞后摆动确实在跑（不接鼠标也能测）。
    if (qEnvironmentVariableIsSet("SORALIVE_L2D_SWEEP")) {
        static double sweepT = 0.0;
        sweepT += dt;
        d->gazeX = float(std::sin(sweepT * 2.4));
        d->gazeY = 0.0f;
    }

    d->resetParams();

    // 呼吸：3.2 秒一个周期，0..1
    d->breathPhase += dt;
    const double breath = 0.5 + 0.5 * std::sin(d->breathPhase * 2.0 * M_PI / 3.2);
    d->setParam(kBreath, float(breath));

    // 眨眼：随机间隔，闭合 90ms / 保持 40ms / 张开 140ms
    double eyeOpen = 1.0;
    if (d->blinkElapsed >= 0.0) {
        d->blinkElapsed += dt;
        const double t = d->blinkElapsed;
        if (t < 0.09)
            eyeOpen = 1.0 - t / 0.09;
        else if (t < 0.13)
            eyeOpen = 0.0;
        else if (t < 0.27)
            eyeOpen = (t - 0.13) / 0.14;
        else {
            eyeOpen = 1.0;
            d->blinkElapsed = -1.0;
            d->blinkCountdown = 2.2 + QRandomGenerator::global()->bounded(3.3);
        }
    } else {
        d->blinkCountdown -= dt;
        if (d->blinkCountdown <= 0.0)
            d->blinkElapsed = 0.0;
    }
    d->setParam(kEyeLOpen, float(eyeOpen));
    d->setParam(kEyeROpen, float(eyeOpen));

    // 视线跟随
    d->setParam(kAngleX, d->gazeX * 30.0f);
    d->setParam(kAngleY, -d->gazeY * 30.0f);
    d->setParam(kEyeBallX, d->gazeX);
    d->setParam(kEyeBallY, -d->gazeY);
    d->setParam(kBodyX, d->gazeX * 10.0f);
    d->setParam(kBodyY, -d->gazeY * 5.0f);

    // 口型
    d->setParam(kMouthOpenY, d->mouth);

    // 动作层（覆盖在上面的默认状态之上）
    if (d->current >= 0) {
        const Impl::Motion& m = d->motions[d->current];
        d->motionTime += dt;
        const double t = d->motionTime;
        const double inSec = m.fadeIn / 1000.0;
        const double outSec = m.fadeOut / 1000.0;

        if (t > m.duration + outSec) {
            if (d->loop) {
                d->motionTime = 0.0;
            } else {
                d->current = -1;
            }
        }
        if (d->current >= 0) {
            float w = 1.0f;
            if (inSec > 0.001 && t < inSec)
                w = float(t / inSec);
            else if (t > m.duration && outSec > 0.001)
                w = float(std::max(0.0, 1.0 - (t - m.duration) / outSec));

            const double frame = std::min(t, m.duration) * m.fps;
            const int f0 = int(frame);
            const float frac = float(frame - f0);
            for (const Impl::Curve& c : m.curves) {
                const int n = c.values.size();
                if (n == 0)
                    continue;
                const int i0 = std::min(f0, n - 1);
                const int i1 = std::min(f0 + 1, n - 1);
                const float v = c.values[i0] * (1.0f - frac) + c.values[i1] * frac;
                d->moc->SetParamValue(c.index, v, w);
            }
        }
    }

    // 物理：必须在参数（呼吸/视线/动作）都写好之后、Moc::Update 之前跑，
    // 它输出的是 PARAM_HAIR_* / PARAM_CLOTH_* 这类目标参数。
    // Cubism 2.1 的物理积分以 1/30 s 为固定步长，渲染若是 60 fps 就按累计时间补齐，
    // 否则头发摆动速度会随刷新率翻倍。
    if (!d->physics.empty()) {
        d->physAccMs += dt * 1000.0;
        int steps = 0;
        while (d->physAccMs >= 33.0 && steps < 3) {
            d->physElapsedMs += 33;
            for (auto& h : d->physics)
                h->Update(d->moc.get(), d->physElapsedMs);
            d->physAccMs -= 33.0;
            ++steps;
        }
        if (steps == 3)
            d->physAccMs = 0.0;   // 严重掉帧时丢弃积压，避免物理追帧抖成一片
    }

    d->moc->Update();
    d->moc->Resolve();

    // 动画自检：确认每帧顶点确实在变，且物理输出在动（SORALIVE_L2D_TRACE=1）
    if (qEnvironmentVariableIsSet("SORALIVE_L2D_TRACE")) {
        static int traceN = 0;
        static int seqD0 = -2;
        if (traceN++ % 30 == 0) {
            if (seqD0 == -2) {
                int sc = 0;
                const int* sq = d->moc->GetRenderSequence(sc);
                seqD0 = sc > 0 ? sq[0] : -1;
            }
            auto pv = [this](const char* id) {
                const int pi = d->idx(QString::fromLatin1(id));
                return pi >= 0 ? d->moc->GetParamValue(pi) : 0.0f;
            };
            double vsum = 0;
            if (seqD0 >= 0) {
                const float* v = d->moc->GetDrawableVertices(seqD0);
                const int vc = d->moc->GetDrawableVertexCount(seqD0);
                for (int i = 0; i < vc * 2; ++i)
                    vsum += v[i];
            }
            qInfo("[L2D-TRACE] frame=%d vsum=%.3f mouth=%.2f gaze=(%.2f,%.2f) "
                  "hair=(%.3f,%.3f,%.3f) cloth=%.3f",
                  traceN, vsum, d->mouth, d->gazeX, d->gazeY, pv("PARAM_HAIR_FRONT"),
                  pv("PARAM_HAIR_SIDE"), pv("PARAM_HAIR_BACK"), pv("PARAM_CLOTH_SIDE"));
        }
    }
}

void Live2DModel::paint(QPainter* p, const QRectF& area, double opacity)
{
    if (!d->moc || area.isEmpty() || opacity <= 0.001)
        return;

    const double cw = d->moc->GetCanvasWidth();
    const double ch = d->moc->GetCanvasHeight();
    if (cw <= 0 || ch <= 0)
        return;
    const double sx = area.width() / cw;
    const double sy = area.height() / ch;
    int seqCount = 0;
    const int* seq = d->moc->GetRenderSequence(seqCount);

    p->save();
    p->setRenderHint(QPainter::Antialiasing, false);
    p->setRenderHint(QPainter::SmoothPixmapTransform, true);

    for (int k = 0; k < seqCount; ++k) {
        const int di = seq[k];
        const int vc = d->moc->GetDrawableVertexCount(di);
        const int ic = d->moc->GetDrawableVertexIndexCount(di);
        if (vc <= 0 || ic <= 0)
            continue;
        const float* vtx = d->moc->GetDrawableVertices(di);
        const float* uv = d->moc->GetDrawableVertexUvs(di);
        const uint16_t* idx = d->moc->GetDrawableVertexIndices(di);
        const int ti = d->moc->GetDrawableTextureIndex(di);
        const float op = d->moc->GetDrawableOpacity(di);
        const double drawOp = opacity * double(op);
        if (drawOp <= 0.003)
            continue;
        if (ti < 0 || ti >= d->textures.size() || d->textures.at(ti).isNull())
            continue;
        const QImage& tex = d->textures.at(ti);

        p->setOpacity(drawOp);
        for (int t = 0; t + 2 < ic; t += 3) {
            const int i0 = idx[t], i1 = idx[t + 1], i2 = idx[t + 2];
            if (i0 >= vc || i1 >= vc || i2 >= vc)
                continue;
            auto toScreen = [&](int i) {
                return QPointF(area.left() + vtx[i * 2] * sx, area.top() + vtx[i * 2 + 1] * sy);
            };
            auto toTex = [&](int i) {
                return QPointF(uv[i * 2] * tex.width(), (1.0 - uv[i * 2 + 1]) * tex.height());
            };
            const QPointF s0 = toScreen(i0), s1 = toScreen(i1), s2 = toScreen(i2);
            QTransform tf;
            if (!affineFromTriangles(s0, s1, s2, toTex(i0), toTex(i1), toTex(i2), tf))
                continue;

            QPainterPath tri;
            tri.moveTo(s0);
            tri.lineTo(s1);
            tri.lineTo(s2);
            tri.closeSubpath();

            p->save();
            p->setClipPath(tri, Qt::IntersectClip);
            p->setWorldTransform(tf, true);
            p->drawImage(QPointF(0, 0), tex);
            p->restore();
        }
    }
    p->restore();
}

const QVector<QImage>& Live2DModel::textures() const
{
    static const QVector<QImage> kEmpty;
    return d ? d->textures : kEmpty;
}

void Live2DModel::buildDrawData(QVector<float>& verts, QVector<quint32>& indices,
                                QVector<DrawRange>& ranges) const
{
    verts.clear();
    indices.clear();
    ranges.clear();
    if (!d->moc)
        return;

    int seqCount = 0;
    const int* seq = d->moc->GetRenderSequence(seqCount);
    quint32 base = 0;
    for (int k = 0; k < seqCount; ++k) {
        const int di = seq[k];
        const int vc = d->moc->GetDrawableVertexCount(di);
        const int ic = d->moc->GetDrawableVertexIndexCount(di);
        const float op = d->moc->GetDrawableOpacity(di);
        const int ti = d->moc->GetDrawableTextureIndex(di);
        if (vc <= 0 || ic <= 0 || op <= 0.003f)
            continue;
        if (ti < 0 || ti >= d->textures.size() || d->textures.at(ti).isNull())
            continue;

        const float* v = d->moc->GetDrawableVertices(di);
        const float* uv = d->moc->GetDrawableVertexUvs(di);
        const uint16_t* idx = d->moc->GetDrawableVertexIndices(di);

        DrawRange r;
        r.texture = ti;
        r.opacity = op;
        r.firstIndex = int(indices.size());
        r.indexCount = ic;
        indices.reserve(indices.size() + ic);
        for (int t = 0; t < ic; ++t)
            indices.append(base + quint32(idx[t]));

        verts.reserve(verts.size() + vc * 4);
        for (int i = 0; i < vc; ++i) {
            verts.append(v[i * 2]);
            verts.append(v[i * 2 + 1]);
            verts.append(uv[i * 2]);
            verts.append(uv[i * 2 + 1]);
        }
        ranges.append(r);
        base += quint32(vc);
    }
}

QString Live2DModel::hitTest(const QPointF& canvasPos)
{
    if (!d->moc)
        return QString();
    for (int i = d->hitAreas.size() - 1; i >= 0; --i) {
        const int di = d->hitAreas.at(i).second;
        const int vc = d->moc->GetDrawableVertexCount(di);
        if (vc <= 0)
            continue;
        const float* v = d->moc->GetDrawableVertices(di);
        float minX = v[0], maxX = v[0], minY = v[1], maxY = v[1];
        for (int k = 1; k < vc; ++k) {
            minX = std::min(minX, v[k * 2]);
            maxX = std::max(maxX, v[k * 2]);
            minY = std::min(minY, v[k * 2 + 1]);
            maxY = std::max(maxY, v[k * 2 + 1]);
        }
        if (canvasPos.x() >= minX && canvasPos.x() <= maxX && canvasPos.y() >= minY
            && canvasPos.y() <= maxY)
            return d->hitAreas.at(i).first;
    }
    return QString();
}
