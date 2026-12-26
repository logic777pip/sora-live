#include "MemoryTools.h"

#include "MemoryStore.h"

#include <QDateTime>
#include <QJsonValue>
#include <QRegularExpression>
#include <QStringList>

namespace {

QJsonObject param(const QString& type, const QString& desc)
{
    QJsonObject o;
    o[QStringLiteral("type")] = type;
    o[QStringLiteral("description")] = desc;
    return o;
}

QJsonObject funcSchema(const QString& name, const QString& desc, const QJsonObject& props,
                       const QStringList& required)
{
    QJsonObject params;
    params[QStringLiteral("type")] = QStringLiteral("object");
    params[QStringLiteral("properties")] = props;
    if (!required.isEmpty())
        params[QStringLiteral("required")] = QJsonArray::fromStringList(required);

    QJsonObject fn;
    fn[QStringLiteral("name")] = name;
    fn[QStringLiteral("description")] = desc;
    fn[QStringLiteral("parameters")] = params;

    QJsonObject tool;
    tool[QStringLiteral("type")] = QStringLiteral("function");
    tool[QStringLiteral("function")] = fn;
    return tool;
}

// [[ 记住: … ]] / [[回忆：…]] / [[忘记: …]]，全半角冒号都吃
const QRegularExpression& protoRe()
{
    static const QRegularExpression re(
        QStringLiteral("\\[\\[\\s*(记住|记一下|记下|记忆|回忆|想起|查记忆|翻记忆|忘记|忘掉)"
                       "\\s*[:：]?\\s*([^\\[\\]]{1,300}?)\\s*\\]\\]"));
    return re;
}

enum class Kind { Save, Search, Forget };

Kind kindOf(const QString& verb)
{
    if (verb.contains(QStringLiteral("忘")))
        return Kind::Forget;
    if (verb.contains(QStringLiteral("回")) || verb.contains(QStringLiteral("想"))
        || verb.contains(QStringLiteral("查")) || verb.contains(QStringLiteral("翻")))
        return Kind::Search;
    return Kind::Save;
}

QString sanitizePayload(QString s)
{
    s = s.trimmed();
    // 模型常把结尾的句号/引号一起塞进参数里
    while (!s.isEmpty()) {
        const QChar c = s.back();
        if (c == QChar(0x3002) || c == QChar(0xFF0C) || c == QChar(',') || c == QChar('.')
            || c == QChar(0x3001) || c == QChar('"') || c == QChar(0x201D))
            s.chop(1);
        else
            break;
    }
    return s.trimmed();
}

} // namespace

QJsonArray MemoryTools::schema()
{
    QJsonArray arr;

    {
        QJsonObject props;
        props[QStringLiteral("content")] =
            param(QStringLiteral("string"), QStringLiteral("要记住的内容，写成一句完整、脱离上下文也能看懂的话"));
        QJsonObject tags;
        tags[QStringLiteral("type")] = QStringLiteral("array");
        tags[QStringLiteral("description")] = QStringLiteral("可选，2-4 个关键词，方便以后检索");
        QJsonObject items;
        items[QStringLiteral("type")] = QStringLiteral("string");
        tags[QStringLiteral("items")] = items;
        props[QStringLiteral("tags")] = tags;
        arr.append(funcSchema(QStringLiteral("memory_save"),
                              QStringLiteral("把值得长期记住的事写进记忆库。只有用户明确要求记住、"
                                             "或者出现以后会反复用到的信息（约定、喜好、身体状况、"
                                             "重要日期）时才用。闲聊不要写。"),
                              props, {QStringLiteral("content")}));
    }
    {
        QJsonObject props;
        props[QStringLiteral("query")] =
            param(QStringLiteral("string"), QStringLiteral("检索关键词，用名词短语，不要整句"));
        arr.append(funcSchema(QStringLiteral("memory_search"),
                              QStringLiteral("在长期记忆库里搜索。当用户提到过去的事情、"
                                             "而你当前对话里没有这段信息时调用。"),
                              props, {QStringLiteral("query")}));
    }
    {
        QJsonObject props;
        props[QStringLiteral("query")] =
            param(QStringLiteral("string"), QStringLiteral("要删掉的记忆的 id，或足以定位它的关键词"));
        arr.append(funcSchema(QStringLiteral("memory_forget"),
                              QStringLiteral("删掉一条记忆。只在用户明确要求忘记某事时用。"),
                              props, {QStringLiteral("query")}));
    }
    return arr;
}

QString MemoryTools::promptSection()
{
    return QStringLiteral(
        "【记忆笔记】\n"
        "你随身带着一本小本子，上面记着以前的事，会一直留着，下次醒来还在。可以随时翻，也可以随时往上写。\n"
        "要翻本子的时候，这一轮就只写一行，别的什么都别写：\n"
        "  [[回忆: 关键词]]\n"
        "要往上写的时候，这一轮也只写一行：\n"
        "  [[记住: 内容]]\n"
        "例如悠问「你还记得我上次说的那个梦吗」，你就只回：[[回忆: 那个梦]]\n"
        "例如悠说「记住，下周三我要去医院」，你就只回：[[记住: 下周三悠要去医院]]\n"
        "翻完、写完，我会把结果告诉你，你再接着说话。\n"
        "如果悠只是在说现在的事，就正常回话，不要乱翻本子。");
}

bool MemoryTools::hasProtocol(const QString& text)
{
    return protoRe().match(text).hasMatch();
}

QVector<MemToolCall> MemoryTools::parseTextProtocol(const QString& text)
{
    QVector<MemToolCall> out;
    auto it = protoRe().globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString verb = m.captured(1);
        const QString payload = sanitizePayload(m.captured(2));
        if (payload.isEmpty())
            continue;

        MemToolCall c;
        c.source = QStringLiteral("text");
        const Kind k = kindOf(verb);
        if (k == Kind::Save) {
            c.name = QStringLiteral("memory_save");
            c.args[QStringLiteral("content")] = payload;
        } else if (k == Kind::Search) {
            c.name = QStringLiteral("memory_search");
            c.args[QStringLiteral("query")] = payload;
        } else {
            c.name = QStringLiteral("memory_forget");
            c.args[QStringLiteral("query")] = payload;
        }
        out.append(c);
    }
    return out;
}

QString MemoryTools::stripProtocol(const QString& text)
{
    QString s = text;
    s.remove(protoRe());
    return s.trimmed();
}

bool MemoryTools::matchExplicitSave(const QString& userText, QString* payload)
{
    const QString s = userText.trimmed();
    if (s.isEmpty())
        return false;

    // 「记住，下周三要去复查」「帮我记一下：猫粮快没了」「记住了，我对花粉过敏」
    static const QRegularExpression re(
        QStringLiteral("^(?:请|帮我|你|麻烦你|给我)?\\s*(?:记住|记一下|记下来|记着|别忘|"
                       "记个事|记录一下)了?\\s*[，,：:。、]?\\s*(.+)$"));
    const QRegularExpressionMatch m = re.match(s);
    if (!m.hasMatch())
        return false;

    QString body = sanitizePayload(m.captured(1));
    if (body.size() < 2)
        return false;
    if (payload)
        *payload = body;
    return true;
}

bool MemoryTools::looksLikeRecall(const QString& userText)
{
    const QString s = userText.trimmed();
    if (s.size() < 3)
        return false;

    static const QStringList cues = {
        QStringLiteral("上次"), QStringLiteral("上回"), QStringLiteral("之前"), QStringLiteral("以前"),
        QStringLiteral("那天"), QStringLiteral("你说过"), QStringLiteral("我说过"), QStringLiteral("我跟你说"),
        QStringLiteral("你跟我说"), QStringLiteral("还记得"), QStringLiteral("记不记得"),
        QStringLiteral("提过"), QStringLiteral("叫什么"), QStringLiteral("那个事"),
        QStringLiteral("答应"), QStringLiteral("约好"), QStringLiteral("说好的")
    };
    for (const QString& c : cues) {
        if (s.contains(c))
            return true;
    }
    return false;
}

QString MemoryTools::execute(MemoryStore* store, const MemToolCall& call, int searchLimit)
{
    if (!store)
        return QStringLiteral("记忆库不可用。");

    if (call.name == QStringLiteral("memory_save")) {
        QString content = call.args.value(QStringLiteral("content")).toString().trimmed();
        if (content.isEmpty())
            content = call.args.value(QStringLiteral("text")).toString().trimmed();
        content = sanitizePayload(content);
        if (content.isEmpty())
            return QStringLiteral("没拿到要记的内容，记忆没有写入。");

        QStringList tags;
        const QJsonArray arr = call.args.value(QStringLiteral("tags")).toArray();
        for (const QJsonValue& v : arr) {
            const QString t = v.toString().trimmed();
            if (!t.isEmpty())
                tags << t;
        }
        const MemoryItem it = store->add(content, tags);
        return QStringLiteral("已记下（编号 %1）：%2").arg(it.id, it.text);
    }

    if (call.name == QStringLiteral("memory_search")) {
        QString q = call.args.value(QStringLiteral("query")).toString().trimmed();
        if (q.isEmpty())
            q = call.args.value(QStringLiteral("content")).toString().trimmed();
        const QVector<MemoryItem> hits = store->search(q, std::max(1, searchLimit));
        if (hits.isEmpty())
            return QStringLiteral("记忆里没有和「%1」相关的东西。").arg(q);
        QString s = QStringLiteral("和「%1」相关的记忆：\n").arg(q);
        for (const MemoryItem& it : hits) {
            const QDateTime dt = QDateTime::fromMSecsSinceEpoch(it.createdAt);
            s += QStringLiteral("- [%1] %2（%3）\n")
                     .arg(it.id, it.text, dt.toString(QStringLiteral("M月d日")));
        }
        if (s.endsWith(QChar('\n')))
            s.chop(1);
        return s;
    }

    if (call.name == QStringLiteral("memory_forget")) {
        QString q = call.args.value(QStringLiteral("query")).toString().trimmed();
        if (q.isEmpty())
            q = call.args.value(QStringLiteral("content")).toString().trimmed();
        const bool ok = store->forget(q);
        return ok ? QStringLiteral("已经忘掉了和「%1」有关的那条。").arg(q)
                  : QStringLiteral("记忆里没找到「%1」。").arg(q);
    }

    return QStringLiteral("未知的记忆操作：%1").arg(call.name);
}
