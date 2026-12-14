// (c)2026 Juergen Riegel, mail@juergen-riegel.net
#pragma once

#include <QChar>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QVector>

// Lightweight python colouring for the console (PythonConsoleWidget). Only
// lines that begin with a console prompt (">>> " / "... ") are highlighted -
// everything else in the document is interpreter output and keeps the plain
// default color, so tracebacks and printed values never look like code.
//
// Deliberately not a parser: a single left-to-right scan per line handles
// comments, strings (including triple-quoted ones that span prompt lines) and
// keyword/number/regex-word rules outside them. No python runs here.
class PythonSyntaxHighlighter : public QSyntaxHighlighter
{
public:
    explicit PythonSyntaxHighlighter(QTextDocument* document);

    // Format accessors, also used by the tests to check what landed where.
    static const QTextCharFormat& keywordFormat();
    static const QTextCharFormat& builtinFormat();
    static const QTextCharFormat& stringFormat();
    static const QTextCharFormat& commentFormat();
    static const QTextCharFormat& numberFormat();
    static const QTextCharFormat& decoratorFormat();

protected:
    void highlightBlock(const QString& text) override;

private:
    // previousBlockState() encoding: inside an unterminated triple-quoted
    // string, 1 = \"\"\" and 2 = '''.
    enum StringState { NoString = 0, TripleDouble = 1, TripleSingle = 2 };

    void applyWordRules(const QString& code, int promptLen,
                        const QVector<QPair<int, int>>& skipRanges);

    static QRegularExpression keywordPattern();
    static QRegularExpression builtinPattern();
    static QRegularExpression numberPattern();
    static QRegularExpression decoratorPattern();
};
