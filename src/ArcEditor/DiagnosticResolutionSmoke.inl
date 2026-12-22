// Only run from --diagnostics-ui-smoke-report. Use a private scope, so resolution
// cannot clear real project diagnostics from the same subsystem.
bool ConsolePanel::verifyResolutionSmoke(ProblemsPanel& problems)
{
    using namespace Arc::Core;
    using namespace Arc::Editor;
    auto* severity = problems.findChild<QComboBox*>("ProblemsSeverityFilter");
    auto* system = problems.findChild<QComboBox*>("ProblemsSystemFilter");
    auto* resolved = problems.findChild<QCheckBox*>("ProblemsShowResolved");
    auto* tree = problems.findChild<QTreeWidget*>("ProblemsTree");
    auto* count = problems.findChild<QLabel*>("ProblemsActiveCount");
    if (!severity || !system || !resolved || !tree || !count)
        return false;

    const auto priorFilter = filterEdit_->text();
    const int priorSeverity = severity->currentIndex(), priorSystem = system->currentIndex();
    const bool priorResolved = resolved->isChecked();
    auto& hub = diagnostics();
    Diagnostic failure;
    failure.system = DiagnosticSystem::Recovery;
    failure.scope.session = Uuid::generate();
    failure.severity = DiagnosticSeverity::Error;
    failure.message = "Migration backup conflicts with original scene [BUG-10 smoke]";
    const auto message = QString::fromStdString(failure.message);
    const auto error = QStringLiteral("[error] ") + message;
    const auto info = QStringLiteral("[info] [") + I18n::translate("Resolved") + "] " + message;
    DiagnosticFilter query;
    query.scope = failure.scope;
    query.minimum = DiagnosticSeverity::Error;
    query.includeResolved = true;

    severity->setCurrentIndex(severity->findData(static_cast<int>(failure.severity)));
    system->setCurrentIndex(system->findData(static_cast<int>(failure.system)));
    resolved->setChecked(false);
    filterEdit_->setText(message);
    const auto sync = [&] {
        for (int i = 0; i < 9 && hub.stats().pending; ++i)
            drainNow();
        problems.refreshFromHub();
    };
    const auto rows = [&] { return tree->findItems(message, Qt::MatchExactly, 2); };
    const auto capture = [](QWidget* widget, const char* name) {
        const auto path = qEnvironmentVariable("ARC_SCREENSHOT_DIR");
        if (path.isEmpty())
            return true;
        // Inactive dock tabs can still have their initial minimum size.
        const auto oldSize = widget->size();
        widget->resize(oldSize.expandedTo(QSize(840, 210)));
        const bool saved = Arc::Editor::SmokeScreenshots{}.save(QString::fromLatin1(name),widget->grab().toImage());
        widget->resize(oldSize);
        return saved;
    };

    const int baseline = count->text().toInt();
    hub.publish(failure);
    sync();
    const auto initial = hub.problems(query);
    bool ok = initial.size() == 1 && !initial.front().resolved && initial.front().repeats == 1
        && rows().size() == 1 && count->text().toInt() == baseline + 1 && output_->toPlainText() == error;
    const auto sequence = initial.empty() ? 0 : initial.front().sequence;
    hub.resolve(failure.scope, failure.system);
    sync();
    const auto closed = hub.problems(query);
    ok &= closed.size() == 1 && closed.front().resolved && closed.front().sequence == sequence
        && closed.front().severity == failure.severity && closed.front().repeats == 1
        && rows().isEmpty() && output_->toPlainText() == error + "\n" + info;
    resolved->setChecked(true);
    const auto history = rows();
    ok &= count->text().toInt() == baseline && history.size() == 1 && history.front()->text(4) == "1"
        && history.front()->text(5) == I18n::translate("Resolved")
        && history.front()->foreground(0).color() == Theme::color(Theme::Colors::textSecondary);
    ok &= capture(&problems, "problems-resolved");
    filterEdit_->setText(QStringLiteral("[error]"));
    ok &= output_->toPlainText().count(message) == 1;
    filterEdit_->setText(info);
    ok &= output_->toPlainText() == info;
    filterEdit_->setText(message);
    resolved->setChecked(false);

    hub.publish(failure);
    sync();
    const auto again = hub.problems(query);
    const auto active = rows();
    ok &= again.size() == 1 && !again.front().resolved && again.front().sequence == sequence
        && count->text().toInt() == baseline + 1
        && again.front().repeats == 2 && active.size() == 1 && active.front()->text(4) == "2"
        && active.front()->text(5) == I18n::translate("Active")
        && output_->toPlainText() == error + "\n" + info + "\n" + error + " [" + I18n::translate("repeated %1").arg(2) + "]";
    ok &= capture(this, "console-recurrence");
    ok &= capture(&problems, "problems-recurrence");
    hub.resolve(failure.scope, failure.system);
    sync();
    ok &= rows().isEmpty() && output_->toPlainText().count(error) == 2;
    filterEdit_->setText(priorFilter);
    severity->setCurrentIndex(priorSeverity);
    system->setCurrentIndex(priorSystem);
    resolved->setChecked(priorResolved);
    spdlog::info("BUG-10 resolution smoke sequence={} passed={}", sequence, ok);
    return ok;
}
