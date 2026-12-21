#include "decisionReviewPanel.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>

namespace
{
using revia::diagnostics::DecisionOutcome;
using revia::diagnostics::DecisionRecord;

QString OutcomeLabel(const DecisionOutcome outcome)
{
    switch (outcome)
    {
    case DecisionOutcome::Saved:
        return QStringLiteral("Saved");
    case DecisionOutcome::AlreadyKnown:
        return QStringLiteral("Already known");
    case DecisionOutcome::Skipped:
        return QStringLiteral("Skipped");
    case DecisionOutcome::Refused:
        return QStringLiteral("Refused");
    case DecisionOutcome::Failed:
        break;
    }
    return QStringLiteral("Failed");
}

QString DeciderLabel(const std::string& decider)
{
    if (decider == "companion")
    {
        return QStringLiteral("Her own choice");
    }
    if (decider == "selector")
    {
        return QStringLiteral("Automatic selector");
    }
    if (decider == "research")
    {
        return QStringLiteral("Research");
    }
    return QString::fromStdString(decider);
}

QString WhenLabel(const DecisionRecord& record)
{
    QString text = QDateTime::fromSecsSinceEpoch(static_cast<qint64>(record.epochSeconds)).toString("yyyy-MM-dd HH:mm");
    if (record.turnId != 0)
    {
        text += QStringLiteral("  ·  turn %1").arg(static_cast<qulonglong>(record.turnId));
    }
    return text;
}
}

DecisionReviewPanel::DecisionReviewPanel(revia::runtime::ReviaSession& inputSession, QWidget* parent)
    : QWidget(parent), session(inputSession)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 10, 0, 0);
    layout->setSpacing(10);

    auto* title = new QLabel("Decisions", this);
    title->setObjectName("sectionTitle");
    layout->addWidget(title);

    auto* explanation = new QLabel(
        "Every memory decision from the last 30 days: what was kept, skipped or refused, who decided and why. Refused text is "
        "never recorded. Records are kept for six months; a flagged record stays in this view until then.",
        this);
    explanation->setWordWrap(true);
    explanation->setObjectName("secondaryText");
    layout->addWidget(explanation);

    auto* controls = new QHBoxLayout();
    outcomeFilter = new QComboBox(this);
    outcomeFilter->setObjectName("decisionOutcomeFilter");
    outcomeFilter->addItem("All outcomes", -1);
    for (const DecisionOutcome outcome : {DecisionOutcome::Saved, DecisionOutcome::AlreadyKnown, DecisionOutcome::Skipped,
             DecisionOutcome::Refused, DecisionOutcome::Failed})
    {
        outcomeFilter->addItem(OutcomeLabel(outcome), static_cast<int>(outcome));
    }
    controls->addWidget(outcomeFilter);
    includeArchive = new QCheckBox("Include archive (six months)", this);
    includeArchive->setObjectName("decisionIncludeArchive");
    controls->addWidget(includeArchive);
    controls->addStretch(1);
    summaryLabel = new QLabel(this);
    summaryLabel->setObjectName("decisionSummary");
    controls->addWidget(summaryLabel);
    flagButton = new QPushButton("Flag to watch", this);
    flagButton->setObjectName("decisionFlag");
    flagButton->setEnabled(false);
    controls->addWidget(flagButton);
    layout->addLayout(controls);

    table = new QTableWidget(this);
    table->setObjectName("decisionRecords");
    table->setMinimumHeight(130);
    table->setColumnCount(6);
    table->setHorizontalHeaderLabels({"When", "Decided by", "Outcome", "What", "Why", "Flag"});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    table->verticalHeader()->setVisible(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    // One elided line per decision with the full text on hover, as the memory table does.
    table->setWordWrap(false);
    table->setTextElideMode(Qt::ElideRight);
    table->verticalHeader()->setDefaultSectionSize(30);
    layout->addWidget(table, 1);

    emptyLabel = new QLabel(table->viewport());
    emptyLabel->setObjectName("decisionEmpty");
    emptyLabel->setAlignment(Qt::AlignCenter);
    emptyLabel->setWordWrap(true);
    emptyLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    auto* emptyLayout = new QVBoxLayout(table->viewport());
    emptyLayout->setContentsMargins(24, 24, 24, 24);
    emptyLayout->addWidget(emptyLabel);
    emptyLabel->hide();

    connect(outcomeFilter, &QComboBox::currentIndexChanged, this, [this](int) { Refresh(); });
    connect(includeArchive, &QCheckBox::toggled, this, [this](bool) { Refresh(); });
    connect(table, &QTableWidget::itemSelectionChanged, this, [this]() { UpdateFlagButton(); });
    connect(flagButton, &QPushButton::clicked, this, [this]() { ToggleSelectedFlag(); });

    Refresh();
}

void DecisionReviewPanel::Refresh()
{
    revia::diagnostics::DecisionQuery query;
    query.kind = "memory";
    query.includeArchived = includeArchive->isChecked();
    const int chosen = outcomeFilter->currentData().toInt();
    if (chosen >= 0)
    {
        query.outcome = static_cast<DecisionOutcome>(chosen);
    }

    // Keep the selection on the same decision when new rows arrive above it.
    std::string selectedId;
    const int selectedRow = table->currentRow();
    if (selectedRow >= 0 && static_cast<std::size_t>(selectedRow) < displayed.size())
    {
        selectedId = displayed[static_cast<std::size_t>(selectedRow)].id;
    }

    displayed = session.ReviewDecisions(query);
    Render();

    if (!selectedId.empty())
    {
        const auto found = std::find_if(displayed.begin(), displayed.end(),
            [&selectedId](const DecisionRecord& record) { return record.id == selectedId; });
        if (found != displayed.end())
        {
            const QSignalBlocker block(table);
            table->selectRow(static_cast<int>(std::distance(displayed.begin(), found)));
        }
    }
    UpdateFlagButton();
}

void DecisionReviewPanel::Render()
{
    const QSignalBlocker block(table);
    table->clearContents();
    table->setRowCount(static_cast<int>(displayed.size()));
    int refused = 0;
    int failed = 0;
    for (int row = 0; row < static_cast<int>(displayed.size()); ++row)
    {
        const DecisionRecord& record = displayed[static_cast<std::size_t>(row)];
        refused += record.outcome == DecisionOutcome::Refused ? 1 : 0;
        failed += record.outcome == DecisionOutcome::Failed ? 1 : 0;
        const QString what = record.detail.empty()
                                 ? (record.outcome == DecisionOutcome::Refused ? QStringLiteral("(not recorded)") : QStringLiteral("—"))
                                 : QString::fromStdString(record.detail);
        const QString values[] = {WhenLabel(record), DeciderLabel(record.decider), OutcomeLabel(record.outcome), what,
            QString::fromStdString(record.reason), record.flagged ? QStringLiteral("Flagged") : QString()};
        for (int column = 0; column < 6; ++column)
        {
            auto* item = new QTableWidgetItem(values[column]);
            item->setToolTip(values[column]);
            table->setItem(row, column, item);
        }
    }

    summaryLabel->setText(QStringLiteral("%1 shown  ·  %2 refused  ·  %3 failed").arg(displayed.size()).arg(refused).arg(failed));
    emptyLabel->setText(includeArchive->isChecked() ? "No decisions are recorded for this filter."
                                                    : "No decisions in the last 30 days match this filter.");
    emptyLabel->setVisible(displayed.empty());
}

void DecisionReviewPanel::UpdateFlagButton()
{
    const int row = table->currentRow();
    const bool selected = row >= 0 && static_cast<std::size_t>(row) < displayed.size() && !table->selectedItems().isEmpty();
    flagButton->setEnabled(selected);
    flagButton->setText(selected && displayed[static_cast<std::size_t>(row)].flagged ? "Remove flag" : "Flag to watch");
}

void DecisionReviewPanel::ToggleSelectedFlag()
{
    const int row = table->currentRow();
    if (row < 0 || static_cast<std::size_t>(row) >= displayed.size())
    {
        return;
    }
    const DecisionRecord& record = displayed[static_cast<std::size_t>(row)];
    if (session.FlagDecision(record.id, !record.flagged))
    {
        Refresh();
    }
}
