#pragma once
#include "ViewportWorkspace.h"
#include <QMessageBox>
#include <QTimer>

namespace Arc::Editor {
// The drop and stale-document probes deliberately leave an unsaved draft.
// Exercise the real close prompt, with a timer scoped to this one close.
inline bool closeSmokeDocument(ViewportWorkspace* workspace, QWidget* page)
{
    QObject scope;
    QTimer::singleShot(0, &scope, [workspace] {
        auto* prompt = workspace->window()->findChild<QMessageBox*>("DocumentDraftPrompt");
        if (prompt && prompt->isVisible())
            prompt->button(QMessageBox::Discard)->click();
    });
    return workspace->closeDocumentTab(page);
}
}
