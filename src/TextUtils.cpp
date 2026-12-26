#include "TextUtils.h"

#include "T2sTable.h"

#include <QRegularExpression>
#include <QRandomGenerator>

namespace {
// 表按码点升序生成，二分查找即可
QChar simpOf(QChar c)
{
    const ushort u = c.unicode();
    if (u < 0x4E00 || u > 0x9FFF)
        return c;
    int lo = 0;
    int hi = t2s::kCount - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (t2s::kPairs[mid].t == u)
            return QChar(t2s::kPairs[mid].s);
        if (t2s::kPairs[mid].t < u)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return c;
}
} // namespace

namespace TextUtils {

QString toSimplified(const QString& s)
{
    QString out = s;
    for (int i = 0; i < out.size(); ++i) {
        const QChar c = out.at(i);
        const QChar v = simpOf(c);
        if (v != c)
            out[i] = v;
    }
    return out;
}

QString cleanReply(const QString& raw)
{
    QString s = raw;
    s.remove(QStringLiteral("<|im_end|>"));
    s.remove(QStringLiteral("<|im_start|>"));
    s.remove(QStringLiteral("<|endoftext|>"));
    s.replace(QStringLiteral("<|"), QString());
    s.replace(QStringLiteral("|>"), QString());

    // 去掉角色前缀（模型偶尔会复述「悠：」）
    static const QRegularExpression prefixRe(QStringLiteral("^\\s*(悠|你|穹|assistant|Assistant|AI)\\s*[：:]\\s*"));
    s.remove(prefixRe);

    // markdown 与多余符号
    s.remove(QChar('*'));
    s.remove(QChar('#'));
    s.remove(QChar('`'));
    s.replace(QStringLiteral("~~"), QString());

    // 省略号统一
    s.replace(QRegularExpression(QStringLiteral("\\.{3,}")), QStringLiteral("……"));
    s.replace(QRegularExpression(QStringLiteral("…{2,}")), QStringLiteral("……"));

    // 全角/半角混排清理
    s.replace(QStringLiteral("。，"), QStringLiteral("。"));
    s.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    s.replace(QRegularExpression(QStringLiteral("\\n+")), QStringLiteral(" "));

    s = s.trimmed();
    while (s.startsWith(QChar('"')) || s.startsWith(QChar(0x201C)) || s.startsWith(QChar(0x300C)))
        s.remove(0, 1);
    while (s.endsWith(QChar('"')) || s.endsWith(QChar(0x201D)) || s.endsWith(QChar(0x300D)))
        s.chop(1);
    s = s.trimmed();

    if (s.isEmpty())
        s = QStringLiteral("……嗯。");
    return s;
}

QString ttsText(const QString& input)
{
    QString s = input;
    // 动作 / 旁白括号
    s.remove(QRegularExpression(QStringLiteral("（[^）]{0,40}）")));
    s.remove(QRegularExpression(QStringLiteral("\\([^)]{0,40}\\)")));
    s.remove(QRegularExpression(QStringLiteral("【[^】]{0,40}】")));
    s.remove(QRegularExpression(QStringLiteral("\\[[^\\]]{0,40}\\]")));
    s.remove(QRegularExpression(QStringLiteral("『[^』]{0,60}』")));
    s.remove(QChar(0x201C));
    s.remove(QChar(0x201D));
    s.remove(QChar(0x300C));
    s.remove(QChar(0x300D));
    s.remove(QChar('*'));
    s.remove(QChar('~'));
    s.replace(QStringLiteral("——"), QStringLiteral("，"));
    s.replace(QRegularExpression(QStringLiteral("[\\x{1F300}-\\x{1FAFF}\\x{2600}-\\x{27BF}]")), QString());
    s.replace(QRegularExpression(QStringLiteral("…{2,}")), QStringLiteral("…"));
    s.replace(QRegularExpression(QStringLiteral("\\s+")), QString());
    s = s.trimmed();
    if (s == QStringLiteral("…") || s.isEmpty())
        return QString();
    return s;
}

QStringList splitForTts(const QString& text)
{
    QStringList out;
    QString cur;
    const QString t = text;

    auto flush = [&](bool force) {
        QString s = cur.trimmed();
        cur.clear();
        if (s.isEmpty())
            return;
        if (!force && s.size() < 4)
            return;
        out.append(s);
    };

    for (int i = 0; i < t.size(); ++i) {
        const QChar c = t.at(i);
        cur.append(c);
        const bool end = (c == QChar(0x3002) || c == QChar('!') || c == QChar('?') || c == QChar(0xFF01)
                          || c == QChar(0xFF1F) || c == QChar('\n') || c == QChar(0x2026));
        if (end && cur.trimmed().size() >= 5)
            flush(true);
        else if (cur.size() >= 34)
            flush(true);
    }
    flush(false);
    if (!cur.trimmed().isEmpty() && out.isEmpty())
        out.append(cur.trimmed());

    QStringList cleaned;
    for (const QString& s : out) {
        const QString z = ttsText(s);
        if (!z.isEmpty())
            cleaned.append(z);
    }
    return cleaned;
}

bool looksLikeAsrHallucination(const QString& input)
{
    const QString s = input.trimmed();
    if (s.size() < 2)
        return true;

    static const QStringList junk = {
        QStringLiteral("请不吝点赞"), QStringLiteral("订阅"), QStringLiteral("转发"),
        QStringLiteral("打赏"), QStringLiteral("字幕"), QStringLiteral("谢谢观看"),
        QStringLiteral("明镜与点点"), QStringLiteral("感谢观看"), QStringLiteral("下期再见"),
        QStringLiteral("thanks for watching"), QStringLiteral("subscribe"),
        QStringLiteral("amara.org"), QStringLiteral("♪"), QStringLiteral("music"),
        QStringLiteral("[BLANK_AUDIO]"), QStringLiteral("(音乐)"), QStringLiteral("（音乐）"),
        QStringLiteral("字幕由"), QStringLiteral("中文字幕")
    };
    for (const QString& j : junk) {
        if (s.contains(j, Qt::CaseInsensitive))
            return true;
    }

    // 只有标点 / 拟声
    static const QRegularExpression onlyPunct(
        QStringLiteral("^[\\s，。！？、…~～\\-—.,!?·:：;；\"'“”‘’()（）\\[\\]【】]+$"));
    if (onlyPunct.match(s).hasMatch())
        return true;

    // 注意：这里**不再**过滤整句的括号注释。
    // whisper 把咳嗽、叹气、清嗓子这类非语音写成 "(咳嗽)"，丢掉太干净了——
    // 留着送进模型，她会顺着这个反应一句，比装没听见自然得多。
    // 只拦掉上面 junk 表里的字幕/音乐类标注（那些才是真的没信息）。
    return false;
}

QString randomPatLine()
{
    static const QStringList lines = {
        QStringLiteral("……干什么。"),
        QStringLiteral("别戳。"),
        QStringLiteral("……痒。手拿开。"),
        QStringLiteral("……有事就说。"),
        QStringLiteral("再戳就咬你。"),
        QStringLiteral("……嗯。我在。"),
        QStringLiteral("……头发要被你弄乱了。")
    };
    return lines.at(QRandomGenerator::global()->bounded(lines.size()));
}

} // namespace TextUtils
