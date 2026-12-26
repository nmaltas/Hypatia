#include <QApplication>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMainWindow>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QTabWidget>
#include <QTextDocument>
#include <QTextStream>
#include <QTextCursor>
#include <QMenu>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QCheckBox>
#include <QDialog>
#include <QLineEdit>
#include <QLabel>
#include <QMenuBar>
#include <QStatusBar>
#include <QSettings>
#include <QPainter>
#include <QAbstractTextDocumentLayout>
#include <QTextBlock>
#include <QMouseEvent>
#include <QSet>
#include <QSplitter>
#include <QTabBar>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QDrag>
#include <QIcon>
#include <QTableWidget>
#include <QHeaderView>
#include <QAbstractItemView>
#include <QShowEvent>
#include <QHideEvent>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTextBlockUserData>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QColor>
#include <QHash>
#include <functional>

namespace {

struct Document {
    QPlainTextEdit *editor = nullptr;
    QList<QPlainTextEdit *> views;
    QString text;
    int viewCount = 0;
    QString path;
    QSet<int> breakpoints;
    bool modified = false;
    bool syncing = false;
};

struct OperatorPair {
    QString start;
    QString end;
    QString color;
};

struct PersonalStyleConfig {
    QString suffixes;
    QList<OperatorPair> parentheses = QList<OperatorPair>(10);
    QString lineComment;
    QString lineCommentColor;
    OperatorPair blockComment;
    OperatorPair highlight;
};

struct HighlightState final : QTextBlockUserData {
    bool inBlockComment = false;
    bool inHighlight = false;
    QVector<int> openPairs;
};

static bool isConfiguredForPath(const PersonalStyleConfig &config, const QString &path) {
    if (path.isEmpty()) return false;
    const QString suffix = "." + QFileInfo(path).suffix();
    if (suffix == ".") return false;
    for (const QString &entry : config.suffixes.split(',', Qt::SkipEmptyParts))
        if (entry.trimmed().compare(suffix, Qt::CaseInsensitive) == 0) return true;
    return false;
}

class PersonalHighlighter final : public QSyntaxHighlighter {
public:
    explicit PersonalHighlighter(QTextDocument *document) : QSyntaxHighlighter(document) {}
    void setStyle(PersonalStyleConfig style, bool enabled) {
        config = std::move(style);
        active = enabled;
        rehighlight();
    }

protected:
    void highlightBlock(const QString &text) override {
        if (!active) { setCurrentBlockUserData(new HighlightState); setCurrentBlockState(0); return; }
        HighlightState state;
        if (currentBlock().previous().isValid())
            if (auto *previous = dynamic_cast<HighlightState *>(currentBlock().previous().userData())) state = *previous;
        const auto setColor = [this](int start, int length, const QString &color) {
            if (length > 0 && QColor::isValidColor(color)) {
                QTextCharFormat format;
                format.setForeground(QColor(color));
                setFormat(start, length, format);
            }
        };
        auto tokenAt = [&text](int position, const QString &token) {
            return !token.isEmpty() && position + token.size() <= text.size() &&
                   text.mid(position, token.size()) == token;
        };
        int i = 0;
        while (i < text.size()) {
            if (state.inBlockComment) {
                if (tokenAt(i, config.blockComment.end)) {
                    setColor(i, config.blockComment.end.size(), config.blockComment.color);
                    i += config.blockComment.end.size();
                    state.inBlockComment = false;
                } else {
                    setColor(i, 1, config.blockComment.color);
                    ++i;
                }
                continue;
            }

            // Comment markers always take precedence, including inside highlight spans.
            const bool lineMatches = tokenAt(i, config.lineComment);
            const bool blockMatches = tokenAt(i, config.blockComment.start);
            if (lineMatches || blockMatches) {
                const bool line = lineMatches && (!blockMatches || config.lineComment.size() >= config.blockComment.start.size());
                const QString color = line ? config.lineCommentColor : config.blockComment.color;
                const QString marker = line ? config.lineComment : config.blockComment.start;
                setColor(i, text.size() - i, color);
                if (!line) state.inBlockComment = true;
                i += marker.size();
                if (line) break;
                continue;
            }

            if (state.inHighlight && tokenAt(i, config.highlight.end)) {
                setColor(i, config.highlight.end.size(), config.highlight.color);
                i += config.highlight.end.size();
                state.inHighlight = false;
                continue;
            }
            if (!state.inHighlight && tokenAt(i, config.highlight.start)) {
                setColor(i, config.highlight.start.size(), config.highlight.color);
                i += config.highlight.start.size();
                state.inHighlight = true;
                continue;
            }
            if (state.inHighlight) {
                setColor(i, 1, config.highlight.color);
                ++i;
                continue;
            }

            int bestPair = -1;
            bool isStart = false;
            int bestLength = 0;
            for (int pairIndex = 0; pairIndex < config.parentheses.size(); ++pairIndex) {
                const auto &pair = config.parentheses[pairIndex];
                if (tokenAt(i, pair.start) && pair.start.size() > bestLength) {
                    bestPair = pairIndex; isStart = true; bestLength = pair.start.size();
                }
                if (tokenAt(i, pair.end) && pair.end.size() > bestLength) {
                    bestPair = pairIndex; isStart = false; bestLength = pair.end.size();
                }
            }
            if (bestPair >= 0) {
                const auto &pair = config.parentheses[bestPair];
                const bool validOpen = isStart && (state.openPairs.isEmpty() || bestPair >= state.openPairs.last());
                const bool validClose = !isStart && !state.openPairs.isEmpty() && state.openPairs.last() == bestPair;
                if (validOpen || validClose) {
                    setColor(i, bestLength, pair.color);
                    if (validOpen) state.openPairs.push_back(bestPair);
                    else state.openPairs.removeLast();
                    i += bestLength;
                    continue;
                }
            }
            ++i;
        }
        setCurrentBlockUserData(new HighlightState(state));
        quint32 stateHash = 2166136261u;
        stateHash = (stateHash ^ (state.inBlockComment ? 1u : 0u)) * 16777619u;
        stateHash = (stateHash ^ (state.inHighlight ? 1u : 0u)) * 16777619u;
        for (int pairIndex : state.openPairs)
            stateHash = (stateHash ^ quint32(pairIndex + 1)) * 16777619u;
        setCurrentBlockState(int(stateHash & 0x7fffffff));
    }

private:
    PersonalStyleConfig config;
    bool active = false;
};

class LineNumberEditor;

class LineNumberArea final : public QWidget {
public:
    explicit LineNumberArea(LineNumberEditor *editor);
    QSize sizeHint() const override;
protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
private:
    LineNumberEditor *editor;
};

class LineNumberEditor final : public QPlainTextEdit {
public:
    explicit LineNumberEditor(QWidget *parent = nullptr) : QPlainTextEdit(parent) {
        setAcceptDrops(true);
        viewport()->setAcceptDrops(true);
        lineNumberArea = new LineNumberArea(this);
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateLineNumberAreaWidth(); });
        connect(this, &QPlainTextEdit::updateRequest, this,
                [this](const QRect &rect, int dy) { updateLineNumberArea(rect, dy); });
        connect(this, &QPlainTextEdit::cursorPositionChanged, this,
                [this] { lineNumberArea->update(); });
        updateLineNumberAreaWidth();
    }

    int lineNumberAreaWidth() const {
        int digits = 1;
        int max = qMax(1, blockCount());
        while (max >= 10) {
            max /= 10;
            ++digits;
        }
        return 24 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
    }

    void setBreakpoints(QSet<int> *marks) { breakpoints = marks; lineNumberArea->update(); }
    std::function<void(const QStringList &)> onFilesDropped;
    void paintLineNumbers(QPaintEvent *event) {
        QPainter painter(lineNumberArea);
        painter.fillRect(event->rect(), palette().alternateBase());
        QTextBlock block = firstVisibleBlock();
        int blockNumber = block.blockNumber();
        int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
        int bottom = top + qRound(blockBoundingRect(block).height());
        while (block.isValid() && top <= event->rect().bottom()) {
            if (block.isVisible() && bottom >= event->rect().top()) {
                painter.setPen(palette().color(QPalette::Text));
                if (breakpoints && breakpoints->contains(blockNumber)) {
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(QColor(210, 45, 45));
                    painter.drawEllipse(QPoint(9, top + fontMetrics().height() / 2), 5, 5);
                    painter.setBrush(Qt::NoBrush);
                    painter.setPen(palette().color(QPalette::Text));
                }
                painter.drawText(18, top, lineNumberArea->width() - 22, fontMetrics().height(),
                                 Qt::AlignRight, QString::number(blockNumber + 1));
            }
            block = block.next();
            top = bottom;
            bottom = top + qRound(blockBoundingRect(block).height());
            ++blockNumber;
        }
    }

    void toggleBreakpointAt(int y) {
        QTextBlock block = firstVisibleBlock();
        int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
        while (block.isValid()) {
            const int bottom = top + qRound(blockBoundingRect(block).height());
            if (y >= top && y < bottom) {
                const int line = block.blockNumber();
                if (breakpoints && breakpoints->contains(line))
                    breakpoints->remove(line);
                else
                    breakpoints->insert(line);
                lineNumberArea->update();
                return;
            }
            block = block.next();
            top = bottom;
        }
    }

protected:
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (event->mimeData()->hasUrls()) event->acceptProposedAction();
        else QPlainTextEdit::dragEnterEvent(event);
    }
    void dropEvent(QDropEvent *event) override {
        QStringList paths;
        for (const auto &url : event->mimeData()->urls())
            if (url.isLocalFile()) paths.push_back(url.toLocalFile());
        if (!paths.isEmpty() && onFilesDropped) {
            onFilesDropped(paths);
            event->acceptProposedAction();
        } else QPlainTextEdit::dropEvent(event);
    }
    void resizeEvent(QResizeEvent *event) override {
        QPlainTextEdit::resizeEvent(event);
        const QRect contents = contentsRect();
        lineNumberArea->setGeometry(QRect(contents.left(), contents.top(), lineNumberAreaWidth(), contents.height()));
    }

private:
    LineNumberArea *lineNumberArea = nullptr;
    QSet<int> *breakpoints = nullptr;
    void updateLineNumberAreaWidth() { setViewportMargins(lineNumberAreaWidth(), 0, 0, 0); }
    void updateLineNumberArea(const QRect &rect, int dy) {
        if (dy)
            lineNumberArea->scroll(0, dy);
        else
            lineNumberArea->update(0, rect.y(), lineNumberArea->width(), rect.height());
        if (rect.contains(viewport()->rect()))
            updateLineNumberAreaWidth();
    }
    friend class LineNumberArea;
};

LineNumberArea::LineNumberArea(LineNumberEditor *editor) : QWidget(editor), editor(editor) {}
QSize LineNumberArea::sizeHint() const { return QSize(editor->lineNumberAreaWidth(), 0); }
void LineNumberArea::paintEvent(QPaintEvent *event) { editor->paintLineNumbers(event); }
void LineNumberArea::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton)
        editor->toggleBreakpointAt(event->position().toPoint().y());
    QWidget::mousePressEvent(event);
}

class FindReplaceDialog final : public QDialog {
public:
    explicit FindReplaceDialog(QWidget *parent = nullptr) : QDialog(parent) {
        setWindowTitle("Find and Replace");
        setModal(false);

        auto *layout = new QVBoxLayout(this);
        auto *findRow = new QHBoxLayout;
        findRow->addWidget(new QLabel("Find:", this));
        findInput = new QLineEdit(this);
        findRow->addWidget(findInput);
        layout->addLayout(findRow);

        auto *replaceRow = new QHBoxLayout;
        replaceRow->addWidget(new QLabel("Replace with:", this));
        replaceInput = new QLineEdit(this);
        replaceRow->addWidget(replaceInput);
        layout->addLayout(replaceRow);

        caseSensitive = new QCheckBox("Case sensitive", this);
        wholeWord = new QCheckBox("Exact word", this);
        auto *options = new QHBoxLayout;
        options->addWidget(caseSensitive);
        options->addWidget(wholeWord);
        layout->addLayout(options);

        auto *buttons = new QHBoxLayout;
        auto *findNext = new QPushButton("Find next", this);
        auto *replaceOne = new QPushButton("&Replace", this);
        auto *replaceAll = new QPushButton("Replace all", this);
        buttons->addWidget(findNext);
        buttons->addWidget(replaceOne);
        buttons->addWidget(replaceAll);
        layout->addLayout(buttons);

        replaceShortcut = new QShortcut(QKeySequence(Qt::Key_R), this);
        replaceShortcut->setContext(Qt::ApplicationShortcut);
        replaceShortcut->setEnabled(false);
        connect(replaceShortcut, &QShortcut::activated, this, [this] { if (onReplace) onReplace(); });
        connect(qApp, &QApplication::focusChanged, this,
                [this](QWidget *, QWidget *) { updateReplaceShortcut(); });

        connect(findNext, &QPushButton::clicked, this, [this] { if (onFind) onFind(); });
        connect(replaceOne, &QPushButton::clicked, this, [this] { if (onReplace) onReplace(); });
        connect(replaceAll, &QPushButton::clicked, this, [this] { if (onReplaceAll) onReplaceAll(); });
    }

    QString findText() const { return findInput->text(); }
    void setFindText(const QString &text) { findInput->setText(text); }
    QString replacementText() const { return replaceInput->text(); }
    bool isCaseSensitive() const { return caseSensitive->isChecked(); }
    bool isWholeWord() const { return wholeWord->isChecked(); }

    std::function<void()> onFind;
    std::function<void()> onReplace;
    std::function<void()> onReplaceAll;

protected:
    void showEvent(QShowEvent *event) override {
        QDialog::showEvent(event);
        updateReplaceShortcut();
    }
    void hideEvent(QHideEvent *event) override {
        replaceShortcut->setEnabled(false);
        QDialog::hideEvent(event);
    }

private:
    QLineEdit *findInput = nullptr;
    QLineEdit *replaceInput = nullptr;
    QCheckBox *caseSensitive = nullptr;
    QCheckBox *wholeWord = nullptr;
    QShortcut *replaceShortcut = nullptr;

    void updateReplaceShortcut() {
        QWidget *focus = QApplication::focusWidget();
        const bool typingInField = focus == findInput || focus == replaceInput;
        replaceShortcut->setEnabled(isVisible() && !typingInField);
    }
};

class KeybindDialog final : public QDialog {
public:
    explicit KeybindDialog(QWidget *parent = nullptr) : QDialog(parent) {
        setWindowTitle("Keybinds");
        resize(680, 520);
        auto *layout = new QVBoxLayout(this);
        auto *table = new QTableWidget(this);
        table->setColumnCount(3);
        table->setHorizontalHeaderLabels({"Action", "Shortcut", "Customizable"});
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);

        const QList<QStringList> bindings = {
            {"New tab", "Ctrl+N"}, {"Open file", "Ctrl+O"},
            {"Save", "Ctrl+S"}, {"Save as", "Ctrl+Shift+S"},
            {"Close tab", "Ctrl+W"}, {"Quit Hypatia", "Ctrl+Q"},
            {"Find and replace", "Ctrl+F"}, {"Replace current match", "R"},
            {"Select all", "Ctrl+A"}, {"Copy", "Ctrl+C; Ctrl+Insert"},
            {"Paste", "Ctrl+V; Shift+Insert"}, {"Cut", "Ctrl+X; Shift+Delete"},
            {"Undo", "Ctrl+Z"}, {"Redo", "Ctrl+Y"},
            {"Delete to end of line", "Ctrl+K"},
            {"Move cursor one word left", "Ctrl+Left"},
            {"Move cursor one word right", "Ctrl+Right"},
            {"Move cursor one word up", "Ctrl+Up"},
            {"Move cursor one word down", "Ctrl+Down"},
            {"Move cursor to document start", "Ctrl+Home"},
            {"Move cursor to document end", "Ctrl+End"}
        };
        table->setRowCount(bindings.size());
        for (int row = 0; row < bindings.size(); ++row) {
            table->setItem(row, 0, new QTableWidgetItem(bindings[row][0]));
            table->setItem(row, 1, new QTableWidgetItem(bindings[row][1]));
            table->setItem(row, 2, new QTableWidgetItem("No"));
        }
        layout->addWidget(table);
    }
};

class PersonalStyleDialog final : public QDialog {
public:
    explicit PersonalStyleDialog(PersonalStyleConfig initial, QWidget *parent = nullptr)
        : QDialog(parent), value(std::move(initial)) {
        setWindowTitle("Personal Style");
        auto *layout = new QVBoxLayout(this);
        layout->setSpacing(4);
        layout->setSizeConstraint(QLayout::SetFixedSize);
        auto *suffixRow = new QHBoxLayout;
        suffixRow->addWidget(new QLabel("File suffixes:", this));
        suffixInput = new QLineEdit(value.suffixes, this);
        suffixInput->setPlaceholderText(".abc");
        suffixRow->addWidget(suffixInput);
        layout->addLayout(suffixRow);

        auto *operators = new QWidget(this);
        operators->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        auto *operatorLayout = new QVBoxLayout(operators);
        operatorLayout->setContentsMargins(0, 0, 0, 0);
        operatorLayout->setSpacing(2);
        layout->addWidget(new QLabel("Delimiter pairs — nesting order: lower-numbered pairs can contain higher-numbered pairs.", this));
        for (int i = 0; i < 10; ++i) {
            auto *row = new QWidget(operators);
            row->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            auto *rowLayout = new QHBoxLayout(row);
            rowLayout->setContentsMargins(0, 0, 0, 0);
            rowLayout->addWidget(new QLabel(QString::number(i + 1) + ".", row));
            rowLayout->addWidget(new QLabel("Open", row));
            auto *start = new QLineEdit(value.parentheses[i].start, row);
            rowLayout->addWidget(start, 2);
            rowLayout->addWidget(new QLabel("Close", row));
            auto *end = new QLineEdit(value.parentheses[i].end, row);
            rowLayout->addWidget(end, 2);
            rowLayout->addWidget(new QLabel("Color", row));
            auto *color = new QLineEdit(value.parentheses[i].color, row);
            color->setPlaceholderText("#00FF00");
            rowLayout->addWidget(color, 1);
            starts.push_back(start);
            ends.push_back(end);
            colors.push_back(color);
            rows.push_back(row);
            operatorLayout->addWidget(row);
        }
        layout->addWidget(operators, 0, Qt::AlignTop);

        auto addOperatorRow = [this, layout](const QString &name, bool paired,
                                             QLineEdit *first, QLineEdit *second, QLineEdit *color) {
            auto *row = new QWidget(this);
            auto *rowLayout = new QHBoxLayout(row);
            rowLayout->setContentsMargins(0, 0, 0, 0);
            rowLayout->setSpacing(4);
            auto *nameLabel = new QLabel(name, row);
            nameLabel->setFixedWidth(110);
            rowLayout->addWidget(nameLabel);
            if (paired) {
                rowLayout->addWidget(new QLabel("Start", row));
                rowLayout->addWidget(first, 2);
                rowLayout->addWidget(new QLabel("End", row));
                rowLayout->addWidget(second, 2);
            } else {
                rowLayout->addWidget(first, 1);
            }
            rowLayout->addWidget(new QLabel("Color", row));
            color->setPlaceholderText("#RRGGBB");
            color->setFixedWidth(100);
            rowLayout->addWidget(color);
            layout->addWidget(row);
        };
        lineInput = new QLineEdit(value.lineComment, this);
        lineColorInput = new QLineEdit(value.lineCommentColor, this);
        blockStartInput = new QLineEdit(value.blockComment.start, this);
        blockEndInput = new QLineEdit(value.blockComment.end, this);
        blockColorInput = new QLineEdit(value.blockComment.color, this);
        highlightStartInput = new QLineEdit(value.highlight.start, this);
        highlightEndInput = new QLineEdit(value.highlight.end, this);
        highlightColorInput = new QLineEdit(value.highlight.color, this);
        addOperatorRow("Line comment", false, lineInput, nullptr, lineColorInput);
        addOperatorRow("Block comment", true, blockStartInput, blockEndInput, blockColorInput);
        addOperatorRow("Highlight", true, highlightStartInput, highlightEndInput, highlightColorInput);

        auto *buttons = new QDialogButtonBox(this);
        auto *apply = buttons->addButton("Apply", QDialogButtonBox::AcceptRole);
        buttons->addButton(QDialogButtonBox::Cancel);
        connect(apply, &QPushButton::clicked, this, [this] { applyIfValid(); });
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);
        connect(starts[0], &QLineEdit::textChanged, this, [this] { updateRows(); });
        connect(ends[0], &QLineEdit::textChanged, this, [this] { updateRows(); });
        connect(colors[0], &QLineEdit::textChanged, this, [this] { updateRows(); });
        for (int i = 1; i < starts.size(); ++i) {
            connect(starts[i], &QLineEdit::textChanged, this, [this] { updateRows(); });
            connect(ends[i], &QLineEdit::textChanged, this, [this] { updateRows(); });
            connect(colors[i], &QLineEdit::textChanged, this, [this] { updateRows(); });
        }
        updateRows();
    }

    PersonalStyleConfig config() const { return value; }

private:
    PersonalStyleConfig value;
    QLineEdit *suffixInput = nullptr;
    QVector<QLineEdit *> starts, ends, colors;
    QVector<QWidget *> rows;
    QVector<bool> wasActive = QVector<bool>(10, false);
    bool updatingRows = false;
    QLineEdit *lineInput = nullptr, *lineColorInput = nullptr;
    QLineEdit *blockStartInput = nullptr, *blockEndInput = nullptr, *blockColorInput = nullptr;
    QLineEdit *highlightStartInput = nullptr, *highlightEndInput = nullptr, *highlightColorInput = nullptr;

    static bool colorValid(const QString &text) {
        static const QRegularExpression hex("^#[0-9A-Fa-f]{6}$");
        return text.isEmpty() || hex.match(text).hasMatch();
    }

    void updateRows() {
        if (updatingRows) return;
        updatingRows = true;
        bool enabled = true;
        for (int i = 0; i < rows.size(); ++i) {
            rows[i]->setEnabled(enabled);
            if (enabled && !wasActive[i] && colors[i]->text().trimmed().isEmpty())
                colors[i]->setText("#00FF00");
            wasActive[i] = enabled;
            enabled = enabled && !starts[i]->text().isEmpty() && !ends[i]->text().isEmpty() &&
                      !colors[i]->text().trimmed().isEmpty();
        }
        updatingRows = false;
    }

    void applyIfValid() {
        PersonalStyleConfig candidate;
        candidate.suffixes = suffixInput->text().trimmed();
        const QStringList suffixes = candidate.suffixes.split(',', Qt::SkipEmptyParts);
        QSet<QString> seenSuffixes;
        for (QString suffix : suffixes) {
            suffix = suffix.trimmed();
            if (suffix.size() < 2 || !suffix.startsWith('.') || suffix.contains('/') || suffix.contains('\\')) {
                QMessageBox::warning(this, "Invalid suffix", "Each file suffix must start with a dot, for example .xyz.");
                return;
            }
            const QString key = suffix.toLower();
            if (seenSuffixes.contains(key)) {
                QMessageBox::warning(this, "Duplicate suffix", "File suffixes must be unique, ignoring letter case.");
                return;
            }
            seenSuffixes.insert(key);
        }

        QSet<QString> usedOperators;
        auto addOperator = [&usedOperators](const QString &op) {
            if (op.isEmpty()) return true;
            if (usedOperators.contains(op)) return false;
            usedOperators.insert(op);
            return true;
        };
        for (int i = 0; i < starts.size(); ++i) {
            if (!rows[i]->isEnabled()) {
                candidate.parentheses[i] = {};
                continue;
            }
            const QString start = starts[i]->text();
            const QString end = ends[i]->text();
            const QString color = colors[i]->text().trimmed();
            if (start.isEmpty() != end.isEmpty()) {
                QMessageBox::warning(this, "Incomplete pair", QString("Delimiter pair %1 needs both an opening and closing operator.").arg(i + 1));
                return;
            }
            if (!start.isEmpty() && !colorValid(color)) {
                QMessageBox::warning(this, "Invalid color", QString("Delimiter pair %1 color must use #RRGGBB.").arg(i + 1));
                return;
            }
            if (!start.isEmpty() && color.isEmpty()) {
                QMessageBox::warning(this, "Missing color", QString("Delimiter pair %1 needs a color.").arg(i + 1));
                return;
            }
            if (!addOperator(start) || !addOperator(end)) {
                QMessageBox::warning(this, "Duplicate operator", "Each operator string must be unique across all settings.");
                return;
            }
            candidate.parentheses[i] = {start, end, color};
        }

        candidate.lineComment = lineInput->text();
        candidate.lineCommentColor = lineColorInput->text().trimmed();
        candidate.blockComment = {blockStartInput->text(), blockEndInput->text(), blockColorInput->text().trimmed()};
        candidate.highlight = {highlightStartInput->text(), highlightEndInput->text(), highlightColorInput->text().trimmed()};
        if (candidate.blockComment.start.isEmpty() != candidate.blockComment.end.isEmpty() ||
            candidate.highlight.start.isEmpty() != candidate.highlight.end.isEmpty()) {
            QMessageBox::warning(this, "Incomplete pair", "Block comment and highlight settings each need both operators, or neither.");
            return;
        }
        const QList<QPair<QString, QString>> singleOperators = {
            {candidate.lineComment, candidate.lineCommentColor},
            {candidate.blockComment.start, candidate.blockComment.color},
            {candidate.blockComment.end, candidate.blockComment.color},
            {candidate.highlight.start, candidate.highlight.color},
            {candidate.highlight.end, candidate.highlight.color}
        };
        for (const auto &entry : singleOperators) {
            if (!entry.first.isEmpty() && entry.second.isEmpty()) {
                QMessageBox::warning(this, "Missing color", "Every configured operator needs a color.");
                return;
            }
            if (!entry.first.isEmpty() && !colorValid(entry.second)) {
                QMessageBox::warning(this, "Invalid color", "Colors must use #RRGGBB.");
                return;
            }
            if (!addOperator(entry.first)) {
                QMessageBox::warning(this, "Duplicate operator", "Each operator string must be unique across all settings.");
                return;
            }
        }
        value = std::move(candidate);
        accept();
    }
};

class PaneTabBar final : public QTabBar {
public:
    explicit PaneTabBar(QWidget *parent = nullptr) : QTabBar(parent) { setAcceptDrops(true); }
    QTabWidget *pane = nullptr;
protected:
    void mousePressEvent(QMouseEvent *event) override {
        pressedIndex = tabAt(event->pos());
        pressPosition = event->pos();
        QTabBar::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (pressedIndex >= 0 && (event->buttons() & Qt::LeftButton) &&
            (event->pos() - pressPosition).manhattanLength() >= QApplication::startDragDistance()) {
            auto *mime = new QMimeData;
            mime->setData("application/x-hypatia-tab", QByteArray::number(reinterpret_cast<quintptr>(this)) + ':' + QByteArray::number(pressedIndex));
            auto *drag = new QDrag(this);
            drag->setMimeData(mime);
            pressedIndex = -1;
            drag->exec(Qt::MoveAction);
            return;
        }
        QTabBar::mouseMoveEvent(event);
    }
private:
    int pressedIndex = -1;
    QPoint pressPosition;
};

class PaneTabWidget final : public QTabWidget {
public:
    explicit PaneTabWidget(QWidget *parent = nullptr) : QTabWidget(parent) {
        auto *bar = new PaneTabBar(this);
        bar->pane = this;
        setTabBar(bar);
    }
};

} // namespace

class NotepadWindow final : public QMainWindow {
public:
    NotepadWindow() {
        QCoreApplication::setOrganizationName("Hypatia");
        QCoreApplication::setApplicationName("Hypatia");
        wordWrapEnabled = QSettings().value("editor/wordWrap", true).toBool();
        loadPersonalStyle();
        setWindowTitle("Hypatia");
        resize(900, 650);
        setAcceptDrops(true);

        leftTabs = makeTabWidget();
        setCentralWidget(leftTabs);
        activeTabs = leftTabs;

        auto *fileMenu = menuBar()->addMenu("&File");
        addAction(fileMenu, "&New tab", QKeySequence::New, [this] { newDocument(); });
        addAction(fileMenu, "&Open…", QKeySequence::Open, [this] { openDocument(); });
        fileMenu->addSeparator();
        addAction(fileMenu, "&Save", QKeySequence::Save, [this] { saveCurrent(); });
        addAction(fileMenu, "Save &As…", QKeySequence::SaveAs, [this] { saveCurrentAs(); });
        fileMenu->addSeparator();
        addAction(fileMenu, "&Close tab", QKeySequence("Ctrl+W"), [this] { closeCurrentTab(); });
        addAction(fileMenu, "E&xit", QKeySequence::Quit, [this] { close(); });

        auto *editMenu = menuBar()->addMenu("&Edit");
        addAction(editMenu, "&Find and Replace…", QKeySequence::Find, [this] { showFindReplace(); });

        auto *settingsMenu = menuBar()->addMenu("&Settings");
        addAction(settingsMenu, "&Keybinds…", QKeySequence(), [this] {
            KeybindDialog dialog(this);
            dialog.exec();
        });
        addAction(settingsMenu, "Personal Style…", QKeySequence(), [this] {
            PersonalStyleDialog dialog(personalStyle, this);
            if (dialog.exec() == QDialog::Accepted) {
                personalStyle = dialog.config();
                savePersonalStyle();
                refreshPersonalStyle();
            }
        });

        auto *viewMenu = menuBar()->addMenu("&View");
        auto *wrapAction = viewMenu->addAction("Word wrap");
        wrapAction->setCheckable(true);
        wrapAction->setChecked(wordWrapEnabled);
        connect(wrapAction, &QAction::toggled, this, [this](bool enabled) {
            wordWrapEnabled = enabled;
            QSettings().setValue("editor/wordWrap", enabled);
            for (auto *pane : {leftTabs, rightTabs}) if (pane)
                for (int i = 0; i < pane->count(); ++i)
                    qobject_cast<QPlainTextEdit *>(pane->widget(i))->setLineWrapMode(enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        });

        auto *orientationMenu = viewMenu->addMenu("Split orientation");
        auto *vertical = orientationMenu->addAction("Vertical (side by side)");
        auto *horizontal = orientationMenu->addAction("Horizontal (top and bottom)");
        vertical->setCheckable(true); horizontal->setCheckable(true); vertical->setChecked(true);
        connect(vertical, &QAction::triggered, this, [this, vertical, horizontal] { vertical->setChecked(true); horizontal->setChecked(false); setOrientation(Qt::Horizontal); });
        connect(horizontal, &QAction::triggered, this, [this, vertical, horizontal] { horizontal->setChecked(true); vertical->setChecked(false); setOrientation(Qt::Vertical); });
        newDocument();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        for (auto *pane : {leftTabs, rightTabs}) {
            if (!pane) continue;
            bool belongsToPane = watched == pane || watched == pane->tabBar();
            for (int i = 0; i < pane->count() && !belongsToPane; ++i) {
                auto *editor = qobject_cast<QPlainTextEdit *>(pane->widget(i));
                belongsToPane = watched == editor || (editor && watched == editor->viewport());
            }
            if (belongsToPane) { activeTabs = pane; break; }
        }
        if (event->type() == QEvent::DragEnter) {
            auto *drag = static_cast<QDragEnterEvent *>(event);
            if (drag->mimeData()->hasFormat("application/x-hypatia-tab")) {
                drag->acceptProposedAction();
                return true;
            }
            if (drag->mimeData()->hasUrls()) { drag->acceptProposedAction(); return true; }
        }
        if (event->type() == QEvent::DragMove) {
            auto *drag = static_cast<QDragMoveEvent *>(event);
            if (drag->mimeData()->hasFormat("application/x-hypatia-tab") || drag->mimeData()->hasUrls()) {
                drag->acceptProposedAction();
                return true;
            }
        }
        if (event->type() == QEvent::Drop) {
            auto *drop = static_cast<QDropEvent *>(event);
            if (drop->mimeData()->hasFormat("application/x-hypatia-tab")) {
                const auto parts = drop->mimeData()->data("application/x-hypatia-tab").split(':');
                if (parts.size() == 2) {
                    auto *sourceBar = reinterpret_cast<PaneTabBar *>(parts[0].toULongLong());
                    auto *source = sourceBar ? sourceBar->pane : nullptr;
                    const int from = parts[1].toInt();
                    if (source && activeTabs) {
                        int insertion = -1;
                        if (watched == activeTabs->tabBar())
                            insertion = activeTabs->tabBar()->tabAt(drop->position().toPoint());
                        moveTab(source, from, activeTabs, insertion);
                        drop->acceptProposedAction();
                        return true;
                    }
                }
            }
            QStringList paths;
            for (const auto &url : drop->mimeData()->urls())
                if (url.isLocalFile()) paths.push_back(url.toLocalFile());
            if (!paths.isEmpty()) {
                for (const auto &path : paths) openDocumentPath(path);
                drop->acceptProposedAction();
                return true;
            }
        }
        return QMainWindow::eventFilter(watched, event);
    }

    void closeEvent(QCloseEvent *event) override {
        for (auto *pane : {leftTabs, rightTabs}) if (pane)
        while (pane->count() > 0) {
            if (!closeTab(pane, pane->count() - 1)) {
                event->ignore();
                return;
            }
        }
        event->accept();
    }

private:
    QTabWidget *leftTabs = nullptr;
    QTabWidget *rightTabs = nullptr;
    QTabWidget *activeTabs = nullptr;
    QSplitter *splitter = nullptr;
    Qt::Orientation splitOrientation = Qt::Horizontal;
    FindReplaceDialog *findDialog = nullptr;
    bool wordWrapEnabled = true;
    PersonalStyleConfig personalStyle;
    QHash<QPlainTextEdit *, PersonalHighlighter *> highlighters;

    void loadPersonalStyle() {
        const QJsonObject root = QJsonDocument::fromJson(QSettings().value("personalStyle/config").toByteArray()).object();
        personalStyle.suffixes = root.value("suffixes").toString();
        const QJsonArray pairs = root.value("parentheses").toArray();
        for (int i = 0; i < qMin(10, pairs.size()); ++i) {
            const auto object = pairs[i].toObject();
            personalStyle.parentheses[i] = {object.value("start").toString(), object.value("end").toString(), object.value("color").toString()};
        }
        personalStyle.lineComment = root.value("lineComment").toString();
        personalStyle.lineCommentColor = root.value("lineCommentColor").toString();
        auto readPair = [&root](const QString &key) {
            const auto object = root.value(key).toObject();
            return OperatorPair{object.value("start").toString(), object.value("end").toString(), object.value("color").toString()};
        };
        personalStyle.blockComment = readPair("blockComment");
        personalStyle.highlight = readPair("highlight");
    }

    void savePersonalStyle() {
        QJsonObject root;
        root["suffixes"] = personalStyle.suffixes;
        QJsonArray pairs;
        for (const auto &pair : personalStyle.parentheses)
            pairs.append(QJsonObject{{"start", pair.start}, {"end", pair.end}, {"color", pair.color}});
        root["parentheses"] = pairs;
        root["lineComment"] = personalStyle.lineComment;
        root["lineCommentColor"] = personalStyle.lineCommentColor;
        root["blockComment"] = QJsonObject{{"start", personalStyle.blockComment.start}, {"end", personalStyle.blockComment.end}, {"color", personalStyle.blockComment.color}};
        root["highlight"] = QJsonObject{{"start", personalStyle.highlight.start}, {"end", personalStyle.highlight.end}, {"color", personalStyle.highlight.color}};
        QSettings().setValue("personalStyle/config", QJsonDocument(root).toJson(QJsonDocument::Compact));
    }

    void updateDocumentHighlighting(Document *document) {
        if (!document) return;
        const bool enabled = isConfiguredForPath(personalStyle, document->path);
        for (auto *view : document->views)
            if (highlighters.contains(view)) highlighters.value(view)->setStyle(personalStyle, enabled);
    }

    void refreshPersonalStyle() {
        QSet<Document *> updated;
        for (auto *pane : {leftTabs, rightTabs}) if (pane)
            for (int i = 0; i < pane->count(); ++i) {
                auto *document = static_cast<Document *>(pane->widget(i)->property("document").value<void *>());
                if (document && !updated.contains(document)) {
                    updated.insert(document);
                    updateDocumentHighlighting(document);
                }
            }
    }

    static void addAction(QMenu *menu, const QString &label, const QKeySequence &shortcut,
                          const std::function<void()> &callback) {
        auto *action = menu->addAction(label);
        action->setShortcut(shortcut);
        QObject::connect(action, &QAction::triggered, menu, callback);
    }

    QTabWidget *makeTabWidget() {
        auto *pane = new PaneTabWidget(this);
        pane->setTabsClosable(true); pane->setMovable(false);
        pane->setAcceptDrops(true);
        pane->installEventFilter(this);
        pane->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
        pane->tabBar()->setAcceptDrops(true);
        pane->tabBar()->installEventFilter(this);
        connect(pane, &QTabWidget::tabCloseRequested, this, [this, pane](int i) { closeTab(pane, i); });
        connect(pane, &QTabWidget::currentChanged, this, [this, pane] { if (pane->currentIndex() >= 0) activeTabs = pane; updateWindowTitle(); });
        connect(pane->tabBar(), &QTabBar::customContextMenuRequested, this, [this, pane](const QPoint &pos) {
            const int index = pane->tabBar()->tabAt(pos); if (index < 0) return;
            pane->setCurrentIndex(index); activeTabs = pane;
            QMenu menu(this); auto *move = menu.addAction("Move to other view");
            if (menu.exec(pane->tabBar()->mapToGlobal(pos)) == move) moveToOtherView(pane, index);
        });
        return pane;
    }

    Document *currentDocument() const {
        if (!activeTabs || activeTabs->currentIndex() < 0)
            return nullptr;
        return static_cast<Document *>(activeTabs->widget(activeTabs->currentIndex())->property("document").value<void *>());
    }

    void newDocument(const QString &path = {}) {
        auto *document = new Document;
        document->editor = new LineNumberEditor(activeTabs);
        highlighters.insert(document->editor, new PersonalHighlighter(document->editor->document()));
        registerDocumentView(document, document->editor);
        static_cast<LineNumberEditor *>(document->editor)->setBreakpoints(&document->breakpoints);
        document->editor->installEventFilter(this);
        document->editor->viewport()->installEventFilter(this);
        static_cast<LineNumberEditor *>(document->editor)->setAcceptDrops(true);
        static_cast<LineNumberEditor *>(document->editor)->onFilesDropped = [this](const QStringList &paths) {
            for (const auto &path : paths) openDocumentPath(path);
        };
        document->editor->setLineWrapMode(wordWrapEnabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        document->path = path;
        connect(document->editor, &QPlainTextEdit::modificationChanged, this,
                [this, document] { updateTabTitle(document); });
        const int index = activeTabs->addTab(document->editor, tabLabel(document));
        activeTabs->widget(index)->setProperty("document", QVariant::fromValue(static_cast<void *>(document)));
        activeTabs->setCurrentIndex(index);
        updateDocumentHighlighting(document);
        updateWindowTitle();
    }

    QString tabLabel(const Document *document) const {
        const QString name = document->path.isEmpty() ? "Untitled" : QFileInfo(document->path).fileName();
        return document->modified ? name + "*" : name;
    }

    void updateTabTitle(Document *document) {
        for (auto *pane : {leftTabs, rightTabs}) if (pane)
            for (int i = 0; i < pane->count(); ++i)
                if (pane->widget(i)->property("document").value<void *>() == document) pane->setTabText(i, tabLabel(document));
        updateWindowTitle();
    }

    void updateWindowTitle() {
        auto *document = currentDocument();
        setWindowTitle(document ? tabLabel(document) + " — Hypatia" : "Hypatia");
    }

    void openDocument() {
        const QString path = QFileDialog::getOpenFileName(this, "Open text file");
        if (path.isEmpty())
            return;
        openDocumentPath(path);
    }

    void openDocumentPath(const QString &path) {
        const QString requestedPath = QFileInfo(path).canonicalFilePath().isEmpty()
            ? QFileInfo(path).absoluteFilePath() : QFileInfo(path).canonicalFilePath();
        for (auto *pane : {leftTabs, rightTabs}) if (pane) {
            for (int i = 0; i < pane->count(); ++i) {
                auto *document = static_cast<Document *>(pane->widget(i)->property("document").value<void *>());
                const QFileInfo existingInfo(document->path);
                const QString existingPath = existingInfo.canonicalFilePath().isEmpty()
                    ? existingInfo.absoluteFilePath() : existingInfo.canonicalFilePath();
                if (existingPath != requestedPath) continue;
                if (pane == activeTabs) {
                    pane->setCurrentIndex(i);
                } else {
                    addDocumentView(document);
                }
                return;
            }
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QMessageBox::warning(this, "Open failed", file.errorString());
            return;
        }
        QTextStream stream(&file);
        newDocument(path);
        auto *document = currentDocument();
        document->editor->setPlainText(stream.readAll());
        document->modified = false;
        for (auto *view : document->views) view->document()->setModified(false);
        updateDocumentHighlighting(document);
        updateTabTitle(document);
    }

    void addDocumentView(Document *document) {
        auto *view = new LineNumberEditor(activeTabs);
        highlighters.insert(view, new PersonalHighlighter(view->document()));
        view->setPlainText(document->text);
        view->document()->setModified(document->modified);
        registerDocumentView(document, view);
        view->setBreakpoints(&document->breakpoints);
        view->setLineWrapMode(wordWrapEnabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        view->setAcceptDrops(true);
        view->installEventFilter(this);
        view->viewport()->installEventFilter(this);
        view->onFilesDropped = [this](const QStringList &paths) {
            for (const auto &path : paths) openDocumentPath(path);
        };
        const int index = activeTabs->addTab(view, tabLabel(document));
        view->setProperty("document", QVariant::fromValue(static_cast<void *>(document)));
        activeTabs->setCurrentIndex(index);
        updateDocumentHighlighting(document);
    }

    void registerDocumentView(Document *document, QPlainTextEdit *view) {
        ++document->viewCount;
        document->views.push_back(view);
        connect(view, &QPlainTextEdit::textChanged, this, [this, document, view] {
            if (document->syncing) return;
            document->syncing = true;
            document->text = view->toPlainText();
            document->modified = view->document()->isModified();
            for (auto *other : document->views) {
                if (!other || other == view || other->toPlainText() == document->text) continue;
                const auto oldCursor = other->textCursor();
                const int position = qMin(oldCursor.position(), document->text.size());
                const int anchor = qMin(oldCursor.anchor(), document->text.size());
                other->setPlainText(document->text);
                auto cursor = other->textCursor();
                cursor.setPosition(anchor);
                cursor.setPosition(position, QTextCursor::KeepAnchor);
                other->setTextCursor(cursor);
                other->document()->setModified(document->modified);
            }
            document->syncing = false;
            updateTabTitle(document);
        });
        connect(view, &QObject::destroyed, this, [document] {
            --document->viewCount;
            if (document->viewCount == 0) {
                delete document;
            }
        });
        connect(view, &QObject::destroyed, this, [this, view] { highlighters.remove(view); });
    }

    bool saveDocument(Document *document, bool askPath) {
        if (!document)
            return false;
        QString path = document->path;
        if (askPath || path.isEmpty()) {
            path = QFileDialog::getSaveFileName(this, "Save text file", path);
            if (path.isEmpty())
                return false;
        }
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QMessageBox::warning(this, "Save failed", file.errorString());
            return false;
        }
        QTextStream stream(&file);
        stream << document->text;
        if (stream.status() != QTextStream::Ok) {
            QMessageBox::warning(this, "Save failed", "Could not write the file.");
            return false;
        }
        document->path = path;
        document->modified = false;
        for (auto *view : document->views) view->document()->setModified(false);
        updateDocumentHighlighting(document);
        updateTabTitle(document);
        return true;
    }

    void saveCurrent() { saveDocument(currentDocument(), false); }
    void saveCurrentAs() { saveDocument(currentDocument(), true); }

    bool confirmSave(Document *document) {
        if (!document || !document->modified)
            return true;
        const QString name = document->path.isEmpty() ? "Untitled" : QFileInfo(document->path).fileName();
        const auto choice = QMessageBox::question(
            this, "Unsaved changes", "Save changes to " + name + "?",
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (choice == QMessageBox::Cancel)
            return false;
        return choice == QMessageBox::Discard || saveDocument(document, false);
    }

    bool closeTab(QTabWidget *pane, int index) {
        if (index < 0 || index >= pane->count())
            return true;
        auto *editor = qobject_cast<QPlainTextEdit *>(pane->widget(index));
        auto *document = static_cast<Document *>(editor->property("document").value<void *>());
        if (!confirmSave(document))
            return false;
        pane->removeTab(index);
        document->views.removeAll(editor);
        bool stillOpen = false;
        for (auto *p : {leftTabs, rightTabs}) if (p)
            for (int i = 0; i < p->count(); ++i) stillOpen |= p->widget(i)->property("document").value<void *>() == document;
        if (stillOpen) {
            if (document->editor == editor) {
                for (auto *p : {leftTabs, rightTabs}) if (p) {
                    for (int i = 0; i < p->count(); ++i) {
                        if (p->widget(i)->property("document").value<void *>() == document) {
                            document->editor = qobject_cast<QPlainTextEdit *>(p->widget(i));
                            break;
                        }
                    }
                    if (document->editor != editor) break;
                }
            }
        }
        editor->deleteLater();
        if (rightTabs && (leftTabs->count() == 0 || rightTabs->count() == 0))
            collapseSplit();
        updateWindowTitle();
        return true;
    }

    void closeCurrentTab() { if (activeTabs) closeTab(activeTabs, activeTabs->currentIndex()); }

    void setOrientation(Qt::Orientation orientation) {
        splitOrientation = orientation;
        if (splitter) splitter->setOrientation(orientation);
    }

    void collapseSplit() {
        if (!rightTabs) return;
        while (rightTabs->count() > 0) {
            QWidget *widget = rightTabs->widget(0);
            rightTabs->removeTab(0);
            leftTabs->addTab(widget, tabLabel(static_cast<Document *>(widget->property("document").value<void *>())));
        }
        auto *oldSplitter = splitter;
        rightTabs = nullptr; splitter = nullptr; activeTabs = leftTabs;
        setCentralWidget(leftTabs);
        oldSplitter->deleteLater();
        updateWindowTitle();
    }

    void moveToOtherView(QTabWidget *source, int index) {
        moveTab(source, index, source == leftTabs ? (rightTabs ? rightTabs : nullptr) : leftTabs);
    }

    void moveTab(QTabWidget *source, int index, QTabWidget *target, int insertionIndex = -1) {
        if (target == source && !rightTabs) return;
        if (!rightTabs) {
            rightTabs = makeTabWidget();
            splitter = new QSplitter(splitOrientation, this);
            splitter->addWidget(leftTabs); splitter->addWidget(rightTabs);
            setCentralWidget(splitter);
            if (source == leftTabs) target = rightTabs;
        }
        if (!target || target == source) {
            if (target == source && insertionIndex >= 0 && insertionIndex < target->count())
                target->tabBar()->moveTab(index, insertionIndex);
            return;
        }
        if (target != leftTabs && target != rightTabs) target = source == leftTabs ? rightTabs : leftTabs;
        if (target == source) target = source == leftTabs ? rightTabs : leftTabs;
        if (!target) return;
        auto *movingDocument = static_cast<Document *>(source->widget(index)->property("document").value<void *>());
        for (int i = 0; i < target->count(); ++i) {
            if (target->widget(i)->property("document").value<void *>() == movingDocument) {
                target->setCurrentIndex(i);
                activeTabs = target;
                if (auto *editor = qobject_cast<QPlainTextEdit *>(target->widget(i)))
                    editor->setFocus();
                return;
            }
        }
        if (insertionIndex < 0) insertionIndex = target->count();
        insertionIndex = qBound(0, insertionIndex, target->count());
        QWidget *widget = source->widget(index);
        auto *document = static_cast<Document *>(widget->property("document").value<void *>());
        const int total = leftTabs->count() + rightTabs->count();
        if (total == 1) {
            auto *previousActive = activeTabs;
            activeTabs = target;
            addDocumentView(document);
            activeTabs = previousActive;
        } else {
            source->removeTab(index);
            target->insertTab(insertionIndex, widget, tabLabel(document));
            if (source->count() == 0) { collapseSplit(); return; }
        }
        target->setCurrentIndex(target->count() - 1);
        activeTabs = target;
    }

    void showFindReplace() {
        if (!findDialog) {
            findDialog = new FindReplaceDialog(this);
            findDialog->onFind = [this] { findNext(); };
            findDialog->onReplace = [this] { replaceCurrent(); };
            findDialog->onReplaceAll = [this] { replaceAll(); };
        }
        if (activeTabs && activeTabs->currentIndex() >= 0) {
            auto *editor = qobject_cast<QPlainTextEdit *>(activeTabs->currentWidget());
            if (editor && editor->textCursor().hasSelection())
                findDialog->setFindText(editor->textCursor().selectedText());
        }
        findDialog->show();
        findDialog->raise();
        findDialog->activateWindow();
    }

    QRegularExpression searchExpression() const {
        const QString term = findDialog->findText();
        if (term.isEmpty())
            return {};
        QString pattern = QRegularExpression::escape(term);
        if (findDialog->isWholeWord())
            pattern = "\\b(?:" + pattern + ")\\b";
        QRegularExpression::PatternOptions options = QRegularExpression::UseUnicodePropertiesOption;
        if (!findDialog->isCaseSensitive())
            options |= QRegularExpression::CaseInsensitiveOption;
        return QRegularExpression(pattern, options);
    }

    void findNext() {
        auto *document = currentDocument();
        if (!document || !findDialog)
            return;
        const auto expression = searchExpression();
        if (!expression.isValid() || expression.pattern().isEmpty())
            return;
        auto *editor = document->editor;
        auto cursor = editor->textCursor();
        cursor = editor->document()->find(expression, cursor);
        if (cursor.isNull()) {
            cursor = QTextCursor(editor->document());
            cursor.movePosition(QTextCursor::Start);
            cursor = editor->document()->find(expression, cursor);
        }
        if (cursor.isNull()) {
            statusBar()->showMessage("Text not found", 2500);
            return;
        }
        editor->setTextCursor(cursor);
        editor->setFocus();
    }

    void replaceCurrent() {
        auto *document = currentDocument();
        if (!document || !findDialog)
            return;
        auto cursor = document->editor->textCursor();
        const auto expression = searchExpression();
        const auto match = expression.match(cursor.selectedText());
        if (cursor.hasSelection() && match.hasMatch() && match.capturedStart() == 0 &&
            match.capturedLength() == cursor.selectedText().size()) {
            cursor.insertText(findDialog->replacementText());
        }
        findNext();
    }

    void replaceAll() {
        auto *document = currentDocument();
        if (!document || !findDialog)
            return;
        const auto expression = searchExpression();
        if (!expression.isValid() || expression.pattern().isEmpty())
            return;
        auto *editor = document->editor;
        const QString original = editor->toPlainText();
        QString changed = original;
        changed.replace(expression, findDialog->replacementText());
        if (changed != original)
            editor->setPlainText(changed);
        auto matches = expression.globalMatch(original);
        int count = 0;
        while (matches.hasNext()) {
            matches.next();
            ++count;
        }
        statusBar()->showMessage(QString("Replaced %1 occurrence(s)").arg(count), 2500);
    }
};

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("Hypatia");
    QGuiApplication::setDesktopFileName("hypatia");
    const QIcon icon(":/icons/hypatia.png");
    app.setWindowIcon(icon);
    NotepadWindow window;
    window.setWindowIcon(icon);
    window.show();
    return app.exec();
}
