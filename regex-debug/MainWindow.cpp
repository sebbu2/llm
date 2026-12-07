#include <QApplication>
#include <QMainWindow>
#include <QSplitter>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QComboBox>
#include <QCheckBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QLabel>
#include <QTableWidget>
#include <QHeaderView>
#include <QTextCharFormat>
#include <QGroupBox>
#include <QSpinBox>

#include "RegexPolicyGuard.hpp"
#include "Pcre2StepTracer.hpp"

class RegexCoachWindow : public QMainWindow {
    Q_OBJECT
public:
    RegexCoachWindow() {
        setWindowTitle("Regex Coach Pro — Offline Multi-Engine Step Debugger");
        resize(1240, 820);

        auto* central = new QWidget(this);
        auto* rootLayout = new QVBoxLayout(central);

        // 1. Engine & Modifiers Toolbar
        auto* topBar = new QHBoxLayout();
        engineBox = new QComboBox();
        engineBox->addItems({
            "PCRE2 (libpcre2-8)",
            "PHP ereg (POSIX ERE)",
            "grep (POSIX BRE)",
            "grep -E (POSIX ERE)",
            "JavaScript (ECMAScript)"
        });
        topBar->addWidget(new QLabel("Engine:"));
        topBar->addWidget(engineBox);

        chkI = new QCheckBox("i (Caseless)");
        chkM = new QCheckBox("m (Multiline)");
        chkS = new QCheckBox("s (Dotall)");
        chkX = new QCheckBox("x (Extended)");
        chkU = new QCheckBox("u (UTF/UCP)");
        chkUngreedy = new QCheckBox("U (Ungreedy)");
        for (auto* cb : {chkI, chkM, chkS, chkX, chkU, chkUngreedy}) {
            topBar->addWidget(cb);
            connect(cb, &QCheckBox::toggled, this, &RegexCoachWindow::recompileAndTrace);
        }
        topBar->addStretch();
        rootLayout->addLayout(topBar);

        // 2. Feature Policy Guard Bar (Warn / Disable costly features)
        auto* policyGroup = new QGroupBox("Feature Policy Guard (Costly Constructs)");
        auto* policyLayout = new QHBoxLayout(policyGroup);
        auto makePolicyCombo = [&](const QString& label, PolicyAction def) {
            policyLayout->addWidget(new QLabel(label));
            auto* c = new QComboBox();
            c->addItems({"Allow", "Warn", "Disable"});
            c->setCurrentIndex(static_cast<int>(def));
            connect(c, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &RegexCoachWindow::recompileAndTrace);
            policyLayout->addWidget(c);
            return c;
        };
        polLookahead  = makePolicyCombo("Lookahead:", PolicyAction::Warn);
        polLookbehind = makePolicyCombo("Lookbehind:", PolicyAction::Warn);
        polRecursion  = makePolicyCombo("Recursion:", PolicyAction::Disable);
        polBackref    = makePolicyCombo("Backrefs:", PolicyAction::Allow);
        polNested     = makePolicyCombo("Nested Quantifiers:", PolicyAction::Warn);

        policyLayout->addWidget(new QLabel("Max Steps:"));
        maxStepsSpin = new QSpinBox();
        maxStepsSpin->setRange(100, 1000000);
        maxStepsSpin->setValue(10000);
        policyLayout->addWidget(maxStepsSpin);
        rootLayout->addWidget(policyGroup);

        // 3. Pattern & Subject Split Panes
        auto* editorSplitter = new QSplitter(Qt::Vertical);
        patternEdit = new QPlainTextEdit();
        patternEdit->setPlaceholderText("Enter regular expression...");
        patternEdit->setPlainText(R"((?<proto>https?)://(?<host>[a-z0-9.-]+)(?::(?<port>\d+))?(/[^\s]*)?)");
        patternEdit->setFont(QFont("Consolas", 12));

        subjectEdit = new QPlainTextEdit();
        subjectEdit->setPlaceholderText("Enter target text to match against...");
        subjectEdit->setPlainText("Connect to https://localhost:8443/api/v1/status or http://example.org/index.html");
        subjectEdit->setFont(QFont("Consolas", 12));

        editorSplitter->addWidget(patternEdit);
        editorSplitter->addWidget(subjectEdit);
        rootLayout->addWidget(editorSplitter, 3);

        // 4. Step Debugger Transport Controls
        auto* stepBar = new QHBoxLayout();
        btnReset    = new QPushButton("|< Reset");
        btnPrev     = new QPushButton("< Step Back");
        btnNext     = new QPushButton("Step Forward >");
        btnNextBt   = new QPushButton("Next Backtrack >>");
        btnEnd      = new QPushButton(">| End");
        stepSlider  = new QSlider(Qt::Horizontal);
        stepLabel   = new QLabel("Step: 0 / 0");
        statusLabel = new QLabel("Ready");

        stepBar->addWidget(btnReset);
        stepBar->addWidget(btnPrev);
        stepBar->addWidget(btnNext);
        stepBar->addWidget(btnNextBt);
        stepBar->addWidget(btnEnd);
        stepBar->addWidget(stepSlider, 1);
        stepBar->addWidget(stepLabel);
        rootLayout->addLayout(stepBar);
        rootLayout->addWidget(statusLabel);

        // 5. Captures & Policy Diagnostics Table
        auto* bottomSplitter = new QSplitter(Qt::Horizontal);
        captureTable = new QTableWidget(0, 4);
        captureTable->setHorizontalHeaderLabels({"Group", "Span", "Value", "State"});
        captureTable->horizontalHeader()->setStretchLastSection(true);

        diagTable = new QTableWidget(0, 3);
        diagTable->setHorizontalHeaderLabels({"Severity", "Offset", "Diagnostic / Policy Rule"});
        diagTable->horizontalHeader()->setStretchLastSection(true);

        bottomSplitter->addWidget(captureTable);
        bottomSplitter->addWidget(diagTable);
        rootLayout->addWidget(bottomSplitter, 2);

        setCentralWidget(central);

        // Wire signals
        connect(patternEdit, &QPlainTextEdit::textChanged, this, &RegexCoachWindow::recompileAndTrace);
        connect(subjectEdit, &QPlainTextEdit::textChanged, this, &RegexCoachWindow::recompileAndTrace);
        connect(engineBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &RegexCoachWindow::recompileAndTrace);
        connect(maxStepsSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &RegexCoachWindow::recompileAndTrace);

        connect(btnReset,  &QPushButton::clicked, [this] { setStepIndex(0); });
        connect(btnPrev,   &QPushButton::clicked, [this] { setStepIndex(currentStep - 1); });
        connect(btnNext,   &QPushButton::clicked, [this] { setStepIndex(currentStep + 1); });
        connect(btnEnd,    &QPushButton::clicked, [this] { setStepIndex(static_cast<int>(session.steps.size()) - 1); });
        connect(btnNextBt, &QPushButton::clicked, [this] {
            for (int i = currentStep + 1; i < static_cast<int>(session.steps.size()); ++i) {
                if (session.steps[i].isBacktrack) { setStepIndex(i); return; }
            }
        });
        connect(stepSlider, &QSlider::valueChanged, this, &RegexCoachWindow::setStepIndex);

        recompileAndTrace();
    }

private slots:
    void recompileAndTrace() {
        std::string pattern = patternEdit->toPlainText().toStdString();
        std::string subject = subjectEdit->toPlainText().toStdString();

        PolicyConfig cfg;
        cfg.lookahead        = static_cast<PolicyAction>(polLookahead->currentIndex());
        cfg.lookbehind       = static_cast<PolicyAction>(polLookbehind->currentIndex());
        cfg.recursion        = static_cast<PolicyAction>(polRecursion->currentIndex());
        cfg.backreference    = static_cast<PolicyAction>(polBackref->currentIndex());
        cfg.nestedQuantifier = static_cast<PolicyAction>(polNested->currentIndex());
        cfg.maxMatchSteps    = static_cast<uint32_t>(maxStepsSpin->value());

        bool blocked = false;
        auto diags = RegexPolicyGuard::analyze(pattern, cfg, blocked);

        diagTable->setRowCount(static_cast<int>(diags.size()));
        for (int r = 0; r < static_cast<int>(diags.size()); ++r) {
            diagTable->setItem(r, 0, new QTableWidgetItem(diags[r].action == PolicyAction::Disable ? "BLOCKED" : "WARNING"));
            diagTable->setItem(r, 1, new QTableWidgetItem(QString::number(diags[r].offset)));
            diagTable->setItem(r, 2, new QTableWidgetItem(QString::fromStdString(diags[r].message)));
        }

        if (blocked) {
            session = TraceSession{};
            stepSlider->setRange(0, 0);
            statusLabel->setText("Execution blocked by Feature Policy Guard.");
            clearHighlights();
            return;
        }

        uint32_t opts = 0;
        if (chkI->isChecked()) opts |= PCRE2_CASELESS;
        if (chkM->isChecked()) opts |= PCRE2_MULTILINE;
        if (chkS->isChecked()) opts |= PCRE2_DOTALL;
        if (chkX->isChecked()) opts |= PCRE2_EXTENDED;
        if (chkU->isChecked()) opts |= (PCRE2_UTF | PCRE2_UCP);
        if (chkUngreedy->isChecked()) opts |= PCRE2_UNGREEDY;

        // Note: Dispatch to Pcre2StepTracer or POSIX/JS NFA tracer based on engineBox->currentIndex()
        session = Pcre2StepTracer::run(pattern, subject, opts, 0, cfg.maxMatchSteps);

        if (!session.compiled) {
            statusLabel->setText(QString("Compile error at offset %1: %2")
                .arg(session.errorOffset)
                .arg(QString::fromStdString(session.errorMessage)));
            stepSlider->setRange(0, 0);
            clearHighlights();
            return;
        }

        int maxIdx = session.steps.empty() ? 0 : static_cast<int>(session.steps.size()) - 1;
        stepSlider->blockSignals(true);
        stepSlider->setRange(0, maxIdx);
        stepSlider->blockSignals(false);

        QString summary = session.matched ? "MATCHED" : "NO MATCH";
        if (session.abortedByStepLimit) summary += " (ABORTED: Step limit reached)";
        statusLabel->setText(QString("%1 — Recorded %2 execution steps.").arg(summary).arg(session.steps.size()));

        setStepIndex(0);
    }

    void setStepIndex(int idx) {
        if (session.steps.empty()) {
            currentStep = 0;
            stepLabel->setText("Step: 0 / 0");
            return;
        }
        if (idx < 0) idx = 0;
        if (idx >= static_cast<int>(session.steps.size())) idx = static_cast<int>(session.steps.size()) - 1;
        currentStep = idx;

        stepSlider->blockSignals(true);
        stepSlider->setValue(currentStep);
        stepSlider->blockSignals(false);

        const auto& st = session.steps[currentStep];
        stepLabel->setText(QString("Step: %1 / %2 %3")
            .arg(currentStep + 1)
            .arg(session.steps.size())
            .arg(st.isBacktrack ? "[BACKTRACK]" : ""));

        // Highlight active pattern token
        QList<QTextEdit::ExtraSelection> patSel;
        if (st.patternLength > 0) {
            QTextEdit::ExtraSelection s;
            s.format.setBackground(QColor(173, 216, 255));
            s.cursor = patternEdit->textCursor();
            s.cursor.setPosition(static_cast<int>(st.patternOffset));
            s.cursor.setPosition(static_cast<int>(st.patternOffset + st.patternLength), QTextCursor::KeepAnchor);
            patSel.append(s);
        }
        patternEdit->setExtraSelections(patSel);

        // Highlight active subject match window
        QList<QTextEdit::ExtraSelection> subSel;
        if (st.subjectCursor >= st.subjectStart) {
            QTextEdit::ExtraSelection s;
            s.format.setBackground(st.isBacktrack ? QColor(255, 210, 160) : QColor(180, 245, 190));
            s.cursor = subjectEdit->textCursor();
            s.cursor.setPosition(static_cast<int>(st.subjectStart));
            s.cursor.setPosition(static_cast<int>(st.subjectCursor), QTextCursor::KeepAnchor);
            subSel.append(s);
        }
        subjectEdit->setExtraSelections(subSel);

        // Update Capture Table for current step
        QString subjText = subjectEdit->toPlainText();
        captureTable->setRowCount(static_cast<int>(st.captures.size()) + 1);
        captureTable->setItem(0, 0, new QTableWidgetItem("$0 (Current Span)"));
        captureTable->setItem(0, 1, new QTableWidgetItem(QString("[%1, %2)").arg(st.subjectStart).arg(st.subjectCursor)));
        captureTable->setItem(0, 2, new QTableWidgetItem(subjText.mid(static_cast<int>(st.subjectStart),
                                                                         static_cast<int>(st.subjectCursor - st.subjectStart))));
        captureTable->setItem(0, 3, new QTableWidgetItem("Active"));

        for (int g = 0; g < static_cast<int>(st.captures.size()); ++g) {
            auto [cs, ce] = st.captures[g];
            captureTable->setItem(g + 1, 0, new QTableWidgetItem(QString("$%1").arg(g + 1)));
            if (cs == std::string::npos) {
                captureTable->setItem(g + 1, 1, new QTableWidgetItem("-"));
                captureTable->setItem(g + 1, 2, new QTableWidgetItem(""));
                captureTable->setItem(g + 1, 3, new QTableWidgetItem("Unset"));
            } else {
                captureTable->setItem(g + 1, 1, new QTableWidgetItem(QString("[%1, %2)").arg(cs).arg(ce)));
                captureTable->setItem(g + 1, 2, new QTableWidgetItem(subjText.mid(static_cast<int>(cs), static_cast<int>(ce - cs))));
                captureTable->setItem(g + 1, 3, new QTableWidgetItem("Captured"));
            }
        }
    }

    void clearHighlights() {
        patternEdit->setExtraSelections({});
        subjectEdit->setExtraSelections({});
        captureTable->setRowCount(0);
    }

private:
    QComboBox *engineBox, *polLookahead, *polLookbehind, *polRecursion, *polBackref, *polNested;
    QCheckBox *chkI, *chkM, *chkS, *chkX, *chkU, *chkUngreedy;
    QSpinBox *maxStepsSpin;
    QPlainTextEdit *patternEdit, *subjectEdit;
    QPushButton *btnReset, *btnPrev, *btnNext, *btnNextBt, *btnEnd;
    QSlider *stepSlider;
    QLabel *stepLabel, *statusLabel;
    QTableWidget *captureTable, *diagTable;

    TraceSession session;
    int currentStep = 0;
};

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    RegexCoachWindow win;
    win.show();
    return app.exec();
}
#include "main.moc"
