#pragma once

#include "Config.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

// 一条长期记忆。文本是主体，tags 只作检索加权，id 用于让模型精确引用 / 遗忘。
struct MemoryItem {
    QString id;
    QString text;
    QStringList tags;
    qint64 createdAt = 0;
    qint64 lastHitAt = 0;
    int hits = 0;

    QJsonObject toJson() const;
    static MemoryItem fromJson(const QJsonObject& o);
};

// 本地 JSON 记忆库。检索是「中文 2-gram + 英文整词」的 overlap 打分，
// 配合时间衰减和命中次数，够用且零依赖——不需要向量库，也不会引入 embedding 模型的额外显存。
class MemoryStore : public QObject {
    Q_OBJECT
public:
    explicit MemoryStore(QObject* parent = nullptr);

    void configure(const MemoryConfig& cfg, const QString& appDir);
    bool enabled() const { return m_cfg.enabled; }
    const MemoryConfig& config() const { return m_cfg; }

    bool load();
    bool save() const;
    QString filePath() const { return m_path; }

    MemoryItem add(const QString& text, const QStringList& tags = QStringList());
    bool forget(const QString& idOrQuery);

    // 命中会顺手更新 hits / lastHitAt，并落盘（节流）
    QVector<MemoryItem> search(const QString& query, int limit);
    QVector<MemoryItem> recent(int limit) const;

    // 注入 system prompt 的精简索引（只有 id + 截断正文）
    QString indexForPrompt(int maxItems) const;
    int count() const { return m_items.size(); }
    QString toPlainList(int limit = 50) const;
    // 命中计数是节流落盘的，退出前调一次补上
    void flush();

signals:
    void changed();

private:
    void prune();
    void touch(int index);

    MemoryConfig m_cfg;
    QString m_dir;
    QString m_path;
    QVector<MemoryItem> m_items;
    qint64 m_lastSaveAt = 0;
    mutable bool m_dirty = false;
};
