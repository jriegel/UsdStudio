// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#include "../../Public/Python/PythonSyntaxHighlighter.h"

#include <QFont>
#include <QVector>

namespace
{
// Prompt prefixes as written by PythonConsoleWidget::appendPrompt(); input
// lines are exactly the ones starting with them, everything else is output.
bool promptLength(const QString& text, int& promptLen)
{
    if (text.startsWith(QLatin1String(">>> ")) || text.startsWith(QLatin1String("... ")))
    {
        promptLen = 4;
        return true;
    }
    if (text == QLatin1String(">>>") || text == QLatin1String("..."))
    {
        promptLen = 3;
        return true;
    }
    promptLen = 0;
    return false;
}

bool overlaps(int start, int end, const QVector<QPair<int, int>>& ranges)
{
    for (const QPair<int, int>& range : ranges)
    {
        if (start < range.second && range.first < end)
            return true;
    }
    return false;
}

QTextCharFormat makeFormat(const QColor& color, bool bold = false, bool italic = false)
{
    QTextCharFormat format;
    format.setForeground(color);
    if (bold)
        format.setFontWeight(QFont::Bold);
    if (italic)
        format.setFontItalic(true);
    return format;
}
} // namespace

PythonSyntaxHighlighter::PythonSyntaxHighlighter(QTextDocument* document)
    : QSyntaxHighlighter(document)
{
}

const QTextCharFormat& PythonSyntaxHighlighter::keywordFormat()
{
    static const QTextCharFormat format = makeFormat(QColor(0, 0, 170), true);
    return format;
}

const QTextCharFormat& PythonSyntaxHighlighter::builtinFormat()
{
    static const QTextCharFormat format = makeFormat(QColor(0, 128, 128));
    return format;
}

const QTextCharFormat& PythonSyntaxHighlighter::stringFormat()
{
    static const QTextCharFormat format = makeFormat(QColor(0, 128, 0));
    return format;
}

const QTextCharFormat& PythonSyntaxHighlighter::commentFormat()
{
    static const QTextCharFormat format = makeFormat(QColor(128, 128, 128), false, true);
    return format;
}

const QTextCharFormat& PythonSyntaxHighlighter::numberFormat()
{
    static const QTextCharFormat format = makeFormat(QColor(128, 0, 128));
    return format;
}

const QTextCharFormat& PythonSyntaxHighlighter::decoratorFormat()
{
    static const QTextCharFormat format = makeFormat(QColor(140, 90, 0));
    return format;
}

QRegularExpression PythonSyntaxHighlighter::keywordPattern()
{
    static const QRegularExpression pattern(QStringLiteral(
        "\\b(?:and|as|assert|async|await|break|class|continue|def|del|elif|else|"
        "|except|finally|for|from|global|if|import|in|is|lambda|nonlocal|not|or|"
        "|pass|raise|return|try|while|with|yield|True|False|None)\\b"));
    return pattern;
}

QRegularExpression PythonSyntaxHighlighter::builtinPattern()
{
    static const QRegularExpression pattern(QStringLiteral(
        "\\b(?:abs|all|any|basestring|bool|bytearray|bytes|callable|chr|complex|"
        "|dict|dir|divmod|enumerate|eval|execfile|filter|float|format|frozenset|"
        "|getattr|globals|hasattr|hash|hex|id|input|int|isinstance|issubclass|iter|"
        "|len|list|locals|map|max|memoryview|min|next|object|oct|open|ord|pow|print|"
        "|property|range|repr|reversed|round|set|setattr|slice|sorted|staticmethod|"
        "|str|sum|super|tuple|type|vars|zip)\\b"));
    return pattern;
}

QRegularExpression PythonSyntaxHighlighter::numberPattern()
{
    static const QRegularExpression pattern(QStringLiteral(
        "\\b(?:0[xX][0-9a-fA-F_]+|0[bB][01_]+|\\d[\\d_]*\\.?[\\d_]*(?:[eE][+-]?\\d+)?|\\.[\\d_]+)\\b"));
    return pattern;
}

QRegularExpression PythonSyntaxHighlighter::decoratorPattern()
{
    static const QRegularExpression pattern(QStringLiteral("@[A-Za-z_][A-Za-z0-9_.]*"));
    return pattern;
}

void PythonSyntaxHighlighter::highlightBlock(const QString& text)
{
    int promptLen = 0;
    if (!promptLength(text, promptLen))
    {
        // Interpreter output: plain, and it never carries a string state -
        // output can only appear between complete statements.
        setCurrentBlockState(NoString);
        return;
    }

    const QString code = text.mid(promptLen);
    const int size = code.size();
    QVector<QPair<int, int>> skipRanges; // string/comment spans, word rules avoid them
    int i = 0;

    // Continuation of a triple-quoted string from the previous prompt line.
    const int state = previousBlockState();
    if (state == TripleDouble || state == TripleSingle)
    {
        const QChar quote = (state == TripleDouble) ? QLatin1Char('"') : QLatin1Char('\'');
        const QString delim(3, quote);
        const int end = code.indexOf(delim, 0);
        if (end < 0)
        {
            setFormat(promptLen, size, stringFormat());
            setCurrentBlockState(state);
            return;
        }
        setFormat(promptLen, end + 3, stringFormat());
        skipRanges.append({0, end + 3});
        i = end + 3;
    }

    while (i < size)
    {
        const QChar c = code.at(i);

        if (c == QLatin1Char('#'))
        {
            setFormat(promptLen + i, size - i, commentFormat());
            skipRanges.append({i, size});
            break; // the rest of the line is the comment
        }

        if (c == QLatin1Char('"') || c == QLatin1Char('\''))
        {
            // String prefixes (f/r/b/u, up to two letters) pick raw handling.
            int prefix = 0;
            while (prefix < 2 && i - prefix - 1 >= 0)
            {
                const QChar p = code.at(i - prefix - 1);
                if (p != QLatin1Char('f') && p != QLatin1Char('F') && p != QLatin1Char('r')
                    && p != QLatin1Char('R') && p != QLatin1Char('b') && p != QLatin1Char('B')
                    && p != QLatin1Char('u') && p != QLatin1Char('U'))
                    break;
                ++prefix;
            }
            // A longer identifier run in front means a plain quote, not a prefix.
            if (i - prefix - 1 >= 0 && code.at(i - prefix - 1).isLetterOrNumber())
                prefix = 0;
            const bool raw = (code.mid(i - prefix, prefix).contains(QLatin1Char('r'))
                              || code.mid(i - prefix, prefix).contains(QLatin1Char('R')));

            const QString triple(3, c);
            if (code.mid(i, 3) == triple)
            {
                const int end = code.indexOf(triple, i + 3);
                if (end < 0)
                {
                    // Runs past the line; the console continues at "... ".
                    setFormat(promptLen + i, size - i, stringFormat());
                    setCurrentBlockState(c == QLatin1Char('"') ? TripleDouble : TripleSingle);
                    return;
                }
                setFormat(promptLen + i, end + 3 - i, stringFormat());
                skipRanges.append({i, end + 3});
                i = end + 3;
                continue;
            }

            int j = i + 1;
            bool closed = false;
            while (j < size)
            {
                if (!raw && code.at(j) == QLatin1Char('\\'))
                {
                    j += 2;
                    continue;
                }
                if (code.at(j) == c)
                {
                    closed = true;
                    break;
                }
                ++j;
            }
            if (closed)
            {
                setFormat(promptLen + i, j + 1 - i, stringFormat());
                skipRanges.append({i, j + 1});
                i = j + 1;
            }
            else
            {
                // Unterminated quote: colour to the end of the line only - the
                // continuation hides behind a prompt on the next block.
                setFormat(promptLen + i, size - i, stringFormat());
                skipRanges.append({i, size});
                break;
            }
            continue;
        }

        ++i;
    }

    setCurrentBlockState(NoString);
    applyWordRules(code, promptLen, skipRanges);
}

void PythonSyntaxHighlighter::applyWordRules(const QString& code, int promptLen,
                                             const QVector<QPair<int, int>>& skipRanges)
{
    struct Rule
    {
        const QRegularExpression& pattern;
        const QTextCharFormat& format;
    };
    const Rule rules[] = {
        {keywordPattern(), keywordFormat()},
        {builtinPattern(), builtinFormat()},
        {numberPattern(), numberFormat()},
        {decoratorPattern(), decoratorFormat()},
    };

    for (const Rule& rule : rules)
    {
        auto it = rule.pattern.globalMatch(code);
        while (it.hasNext())
        {
            const QRegularExpressionMatch match = it.next();
            const int start = int(match.capturedStart());
            const int end = start + int(match.capturedLength());
            if (overlaps(start, end, skipRanges))
                continue; // inside a string or comment
            setFormat(promptLen + start, int(match.capturedLength()), rule.format);
        }
    }
}
