#pragma once

#include "Diagnostics/decisionJournal.h"
#include "Runtime/reviaSession.h"

#include <QWidget>

#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

// The owner's view of the decision journal: what was remembered, skipped, refused or
// failed, who decided, and why. Read-only apart from the watch flag.
class DecisionReviewPanel final : public QWidget
{
  public:
    explicit DecisionReviewPanel(revia::runtime::ReviaSession& session, QWidget* parent = nullptr);

    void Refresh();

  private:
    void Render();
    void UpdateFlagButton();
    void ToggleSelectedFlag();

    revia::runtime::ReviaSession& session;

    QLabel* summaryLabel = nullptr;
    QLabel* emptyLabel = nullptr;
    QComboBox* outcomeFilter = nullptr;
    QCheckBox* includeArchive = nullptr;
    QPushButton* flagButton = nullptr;
    QTableWidget* table = nullptr;
    std::vector<revia::diagnostics::DecisionRecord> displayed;
};
