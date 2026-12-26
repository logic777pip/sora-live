#include "MemoryStore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace {

// 中文没有空格，用 2-gram 当检索单位；英文/数字按整词。
// 停用字单独成 gram 时丢掉，否则「我」「的」这种会让所有条目都像命中。
QStringList gramsOf(const QString& s)
{
    static const QString kStop = QStringLiteral(
        "的了呢吧吗啊呀哦嗯哈是我你他她它这那有和就在都不也还又把被给对与及之"
        "其所以为以于从而且但或如果会要能可以说个些么什怎样没一二三上下着过来去到"
        "好想做看听觉得让待一下那些什么怎么为什么东西时候现在今天明天昨天");

    QStringList out;
    QString cur;
    const auto flush = [&out, &cur]() {
        if (cur.isEmpty())
            return;
        const QString p = cur;
        cur.clear();
        if (p.size() == 1) {
            if (!kStop.contains(p))
                out << p;
            return;
        }
        bool ascii = true;
        for (const QChar c : p) {
            if (c.unicode() > 127) {
                ascii = false;
                break;
            }
        }
        if (ascii) {
            if (p.size() >= 2)
                out << p.toLower();
            return;
        }
        for (int i = 0; i + 2 <= p.size(); ++i) {
            const QString g = p.mid(i, 2);
            if (kStop.contains(g.at(0)) && kStop.contains(g.at(1)))
                continue;
            out << g;
        }
    };

    for (const QChar c : s) {
        if (c.isLetterOrNumber())
            cur += c;
        else
            flush();
    }
    flush();
    out.removeDuplicates();
    return out;
}

QString shorten(const QString& s, int maxChars)
{
    QString t = s.simplified();
    if (t.size() <= maxChars)
        return t;
    return t.left(maxChars) + QStringLiteral("…");
}

} // namespace

QJsonObject MemoryItem::toJson() const
{
    QJsonObject o;
    o[QStringLiteral("id")] = id;
    o[QStringLiteral("text")] = text;
    if (!tags.isEmpty())
        o[QStringLiteral("tags")] = QJsonArray::fromStringList(tags);
    o[QStringLiteral("createdAt")] = static_cast<double>(createdAt);
    o[QStringLiteral("lastHitAt")] = static_cast<double>(lastHitAt);
    o[QStringLiteral("hits")] = hits;
    return o;
}

MemoryItem MemoryItem::fromJson(const QJsonObject& o)
{
    MemoryItem it;
    it.id = o.value(QStringLiteral("id")).toString();
    it.text = o.value(QStringLiteral("text")).toString();
    const QJsonArray arr = o.value(QStringLiteral("tags")).toArray();
    for (const QJsonValue& v : arr) {
        const QString t = v.toString();
        if (!t.isEmpty())
            it.tags << t;
    }
    it.createdAt = static_cast<qint64>(o.value(QStringLiteral("createdAt")).toDouble());
    it.lastHitAt = static_cast<qint64>(o.value(QStringLiteral("lastHitAt")).toDouble());
    it.hits = o.value(QStringLiteral("hits")).toInt();
    return it;
}

MemoryStore::MemoryStore(QObject* parent) : QObject(parent) {}

void MemoryStore::flush()
{
    if (m_dirty)
        save();
}

void MemoryStore::configure(const MemoryConfig& cfg, const QString& appDir)
{
    m_cfg = cfg;
    m_dir = appDir;
    QString rel = cfg.path.isEmpty() ? QStringLiteral("memory/store.json") : cfg.path;
    QFileInfo fi(rel);
    m_path = fi.isAbsolute() ? fi.absoluteFilePath() : QDir(appDir).absoluteFilePath(rel);
}

bool MemoryStore::load()
{
    m_items.clear();
    QFile f(m_path);
    if (!f.open(QIODevice::ReadOnly)) {
        // 首次启动没有文件是正常的，不算失败
        QDir().mkpath(QFileInfo(m_path).absolutePath());
        return true;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    f.close();
    if (!doc.isObject())
        return false;
    const QJsonArray arr = doc.object().value(QStringLiteral("items")).toArray();
    for (const QJsonValue& v : arr) {
        if (!v.isObject())
            continue;
        MemoryItem it = MemoryItem::fromJson(v.toObject());
        if (it.text.trimmed().isEmpty())
            continue;
        if (it.createdAt <= 0)
            it.createdAt = QDateTime::currentMSecsSinceEpoch();
        m_items.append(it);
    }
    return true;
}

bool MemoryStore::save() const
{
    if (m_path.isEmpty())
        return false;
    QDir().mkpath(QFileInfo(m_path).absolutePath());

    QJsonArray arr;
    for (const MemoryItem& it : m_items)
        arr.append(it.toJson());
    QJsonObject root;
    root[QStringLiteral("version")] = 1;
    root[QStringLiteral("savedAt")] = QDateTime::currentDateTime().toString(Qt::ISODate);
    root[QStringLiteral("items")] = arr;

    // 先写临时文件再 rename，避免断电/崩溃写坏整个记忆库
    const QString tmp = m_path + QStringLiteral(".tmp");
    QFile f(tmp);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);
    const bool ok = f.write(data) == data.size();
    f.close();
    if (!ok)
        return false;
    QFile::remove(m_path);
    const bool moved = QFile::rename(tmp, m_path);
    if (moved)
        m_dirty = false;
    return moved;
}

void MemoryStore::prune()
{
    const int maxItems = std::max(20, m_cfg.maxItems);
    while (m_items.size() > maxItems) {
        // 淘汰顺序：最久没被命中 → 创建最早
        int victim = 0;
        qint64 best = std::numeric_limits<qint64>::max();
        for (int i = 0; i < m_items.size(); ++i) {
            const qint64 key = m_items.at(i).lastHitAt > 0 ? m_items.at(i).lastHitAt
                                                           : m_items.at(i).createdAt;
            if (key < best) {
                best = key;
                victim = i;
            }
        }
        m_items.remove(victim);
    }
}

MemoryItem MemoryStore::add(const QString& text, const QStringList& tags)
{
    MemoryItem it;
    it.text = text.simplified();
    it.tags = tags;
    it.createdAt = QDateTime::currentMSecsSinceEpoch();

    // 同一件事反复被记（「记住我要复查」说三次）不该堆三条。
    // 用 2-gram Jaccard 判重，够宽松也够准，不需要再引一套 embedding。
    const QStringList newG = gramsOf(it.text);
    for (int i = 0; i < m_items.size(); ++i) {
        MemoryItem& e = m_items[i];
        if (e.text.compare(it.text, Qt::CaseInsensitive) == 0) {
            e.lastHitAt = it.createdAt;
            save();
            emit changed();
            return e;
        }
        if (newG.isEmpty())
            continue;
        const QStringList oldG = gramsOf(e.text);
        if (oldG.isEmpty())
            continue;
        int inter = 0;
        for (const QString& g : newG) {
            if (oldG.contains(g))
                ++inter;
        }
        // 用重叠系数而不是 Jaccard：同一件事常被改写成更短/更长的说法
        // （「下周三我要去医院复查牙齿」vs「下周三悠要去医院」Jaccard 只有 0.39，
        //   但重叠系数 0.71），Jaccard 会把它们当成两件事。
        const int smaller = std::min(newG.size(), oldG.size());
        const double overlap = smaller > 0 ? double(inter) / double(smaller) : 0.0;
        if (overlap >= 0.65 && inter >= 3) {
            e.lastHitAt = it.createdAt;
            for (const QString& t : tags) {
                if (!e.tags.contains(t))
                    e.tags << t;
            }
            save();
            emit changed();
            return e;
        }
    }

    it.id = QStringLiteral("m%1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyMMddHHmmss")));
    // 同秒重复写入时补后缀
    const QString base = it.id;
    int n = 0;
    for (;;) {
        bool clash = false;
        for (const MemoryItem& e : m_items) {
            if (e.id == it.id) {
                clash = true;
                break;
            }
        }
        if (!clash)
            break;
        it.id = base + QChar('a' + (n++ % 26));
    }

    m_items.append(it);
    prune();
    m_lastSaveAt = it.createdAt;
    save();
    emit changed();
    return it;
}

bool MemoryStore::forget(const QString& idOrQuery)
{
    const QString key = idOrQuery.trimmed();
    if (key.isEmpty())
        return false;

    // 先按 id 精确删
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).id.compare(key, Qt::CaseInsensitive) == 0) {
            m_items.remove(i);
            save();
            emit changed();
            return true;
        }
    }
    // 再按语义命中删（只删最相关的一条，避免一句话清半个库）
    const QVector<MemoryItem> hits = search(key, 1);
    if (hits.isEmpty())
        return false;
    const QString victimId = hits.first().id;
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).id == victimId) {
            m_items.remove(i);
            save();
            emit changed();
            return true;
        }
    }
    return false;
}

void MemoryStore::touch(int index)
{
    if (index < 0 || index >= m_items.size())
        return;
    m_items[index].hits++;
    m_items[index].lastHitAt = QDateTime::currentMSecsSinceEpoch();
    m_dirty = true;
    // 命中不立刻落盘：一次对话里可能连查好几次，等 30 秒再写
    if (m_items[index].lastHitAt - m_lastSaveAt > 30000) {
        m_lastSaveAt = m_items[index].lastHitAt;
        save();
    }
}

QVector<MemoryItem> MemoryStore::search(const QString& query, int limit)
{
    if (!m_cfg.enabled)
        return {};
    const QStringList qg = gramsOf(query);
    if (qg.isEmpty())
        return {};

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QVector<QPair<double, int>> scored;
    scored.reserve(m_items.size());

    for (int i = 0; i < m_items.size(); ++i) {
        const MemoryItem& it = m_items.at(i);
        const QStringList ig = gramsOf(it.text + QChar(' ') + it.tags.join(QChar(' ')));
        if (ig.isEmpty())
            continue;

        int hit = 0;
        for (const QString& g : qg) {
            if (ig.contains(g))
                ++hit;
        }
        if (hit == 0)
            continue;

        // 主体分：query 有多少比例被条目覆盖
        double s = static_cast<double>(hit) / static_cast<double>(qg.size());
        // 时间加成：一个月内线性衰减到 0
        const double days = static_cast<double>(now - it.createdAt) / 86400000.0;
        s += 0.30 * std::max(0.0, 1.0 - days / 30.0);
        // 常用记忆略微加权
        s += std::min(0.15, it.hits * 0.02);
        // 单独一个 2-gram 命中太虚，压一下
        if (hit == 1)
            s *= 0.75;

        if (s >= 0.32)
            scored.append({s, i});
    }

    std::sort(scored.begin(), scored.end(),
              [](const QPair<double, int>& a, const QPair<double, int>& b) { return a.first > b.first; });

    QVector<MemoryItem> out;
    const int n = std::min(std::max(1, limit), static_cast<int>(scored.size()));
    for (int k = 0; k < n; ++k) {
        const int idx = scored.at(k).second;
        touch(idx);
        out.append(m_items.at(idx));
    }
    return out;
}

QVector<MemoryItem> MemoryStore::recent(int limit) const
{
    QVector<MemoryItem> out = m_items;
    std::sort(out.begin(), out.end(), [](const MemoryItem& a, const MemoryItem& b) {
        const qint64 ka = a.lastHitAt > 0 ? a.lastHitAt : a.createdAt;
        const qint64 kb = b.lastHitAt > 0 ? b.lastHitAt : b.createdAt;
        return ka > kb;
    });
    while (out.size() > std::max(1, limit))
        out.removeLast();
    return out;
}

QString MemoryStore::indexForPrompt(int maxItems) const
{
    if (m_items.isEmpty() || maxItems <= 0)
        return QString();
    const QVector<MemoryItem> list = recent(maxItems);
    QString s;
    for (const MemoryItem& it : list) {
        const QDateTime dt = QDateTime::fromMSecsSinceEpoch(it.createdAt);
        s += QStringLiteral("- [%1] %2 · %3\n")
                 .arg(it.id, shorten(it.text, 42), dt.toString(QStringLiteral("M月d日")));
    }
    if (s.endsWith(QChar('\n')))
        s.chop(1);
    return s;
}

QString MemoryStore::toPlainList(int limit) const
{
    const QVector<MemoryItem> list = recent(limit);
    QString s;
    for (const MemoryItem& it : list) {
        const QDateTime dt = QDateTime::fromMSecsSinceEpoch(it.createdAt);
        s += QStringLiteral("%1  [%2]  %3（命中 %4）\n")
                 .arg(dt.toString(QStringLiteral("MM-dd HH:mm")), it.id, it.text)
                 .arg(it.hits);
    }
    return s;
}
