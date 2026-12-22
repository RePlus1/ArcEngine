// Only on --diagnostics-ui-smoke-report with a newly created, exclusive fixture.
if (qEnvironmentVariableIsSet("ARC_EXTERNAL_SCRIPT_SMOKE"))
{
    using namespace Arc::Editor::Settings;
    const auto mode = qEnvironmentVariable("ARC_EXTERNAL_SCRIPT_SMOKE");
    const auto root = projectContext_.root();
    if (root.filename() != "UI062 Project" || !std::filesystem::is_regular_file(root.parent_path()/".ui062-fixture")
        || qEnvironmentVariableIsEmpty("ARC_SCREENSHOT_DIR"))
    {
        QApplication::exit(3);
        return;
    }
    const auto script = projectContext_.scriptsPath()/L"示例 Script.lua";
    const auto graph = projectContext_.scriptsPath()/"Graph.lua";
    const auto path = QDir::toNativeSeparators(QString::fromStdWString(script.wstring()));
    const Arc::Editor::SmokeScreenshots shots;
    nlohmann::json data;
    bool passed = true;
    auto check = [&](bool ok, const char* label) {
        passed &= ok;
        data["checks"].push_back({label,ok});
        return ok;
    };
    auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms,&loop,&QEventLoop::quit);
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    };
    auto run = [&] {
        const auto compiled = Arc::Scripting::compileLogicGraph(Arc::Scripting::defaultLogicGraph());
        if (!check(compiled && Arc::Core::writeTextFileAtomic(graph,compiled.source)
            && Arc::Core::writeTextFileAtomic(script,
                "-- UI062\nlocal p = Transform.get_local_position()\nlocal function update()\n"
                "    local ok = Transform.set_local_position(p)\n    return ok\nend\n"
                "local position = Transform.get_world_position()\nreturn update\n"),"new scripts")) return;
        scanAssets();
        if (assetImportQueue_) assetImportQueue_->waitIdle();
        processCompletedAssetImports();
        assetsPanel_->refresh();
        wait(300);
        auto* files = assetsPanel_->findChild<QListView*>("AssetsContentView");
        auto* output = consolePanel_->findChild<QPlainTextEdit*>();
        auto* problems = problemsPanel_->findChild<QTreeWidget*>("ProblemsTree");
        const auto relative = script.lexically_relative(projectContext_.assetsPath());
        const auto* record = assetRegistry_->find(relative);
        const auto* logic = assetRegistry_->find(graph.lexically_relative(projectContext_.assetsPath()));
        if (!check(files && output && problems && record && logic,"controls and assets")) return;
        const auto scriptId = record->id;
        const auto graphId = logic->id;
        const auto hash = logic->contentHash;
        auto asset = [&](Arc::Core::Uuid id) {
            assetsDock_->raise();
            if (!check(assetsPanel_->selectAsset(id),"select asset")) return;
            wait(80);
            files->doubleClicked(files->currentIndex());
        };
        auto console = [&](const QString& file) {
            consoleDock_->raise();
            output->setPlainText(QStringLiteral("source=[Scripts/%1] line=4").arg(file));
            auto cursor = output->textCursor();
            cursor.movePosition(QTextCursor::Start);
            const auto pt = output->cursorRect(cursor).center();
            QMouseEvent ev(QEvent::MouseButtonDblClick,pt,output->viewport()->mapToGlobal(pt),
                Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(output->viewport(),&ev);
        };
        auto problem = [&](std::size_t line, bool withSource=true) {
            Arc::Core::Diagnostic d;
            d.scope=currentDiagnosticScope();
            d.system=Arc::Core::DiagnosticSystem::Scripting;
            d.severity=Arc::Core::DiagnosticSeverity::Error;
            d.code=Arc::Core::DiagnosticCode::ScriptFailed;
            d.location.asset=scriptId;
            d.location.line=line;
            if (withSource) d.location.source=QString::fromStdWString(relative.generic_wstring()).toStdString();
            d.message="UI062 source "+std::to_string(line);
            Arc::Core::diagnostics().publish(d);
            problemsDock_->raise();
            problemsPanel_->refreshFromHub();
            auto rows=problems->findItems(QString::fromStdString(d.message),Qt::MatchExactly,2);
            if (check(!rows.isEmpty(),"problem row")) problems->itemActivated(rows.first(),0);
        };

        ScriptLaunchProbe probe;
        scriptLaunchProbe=&probe;
        const auto reset=qScopeGuard([] { scriptLaunchProbe=nullptr; });
        int starts=0, handoffs=0;
        QStringList args;
        bool launch=false, fallback=false;
        probe.start=[&](const QString& program,const QStringList& values) {
            ++starts;
            args=values;
            data["launch"].push_back({program.toStdString(),values.join("|").toStdString()});
            return program.endsWith("Missing Editor.exe") ? QProcess::startDetached(program,values) : launch;
        };
        probe.system=[&](const QUrl& url) {
            ++handoffs;
            check(QDir::toNativeSeparators(url.toLocalFile())==path,"fallback target");
            return fallback;
        };
        QTimer watchdog;
        watchdog.setInterval(4000);
        connect(&watchdog,&QTimer::timeout,this,[&] {
            if (auto* modal=qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                check(false,"unexpected modal");
                modal->reject();
            }
        });
        watchdog.start();
        const auto name=QString::fromStdWString(script.filename().wstring());
        if (mode=="client" || mode=="code" || mode=="asset" || mode=="console")
        {
            const auto actual=probe.start;
            probe.start=[&](const QString& program,const QStringList& values) {
                actual(program,values);
                const bool ok=QProcess::startDetached(program,values);
                check(ok,"process started");
                return ok;
            };
            asset(scriptId);
            check(args==QStringList{path},"asset launch");
            if (mode=="asset") return;
            wait(3200);
            console(name);
            check(args==QStringList{"--goto",path+":4"},"console launch");
            if (mode=="console") return;
            wait(3800);
            problem(7);
            check(starts==3 && !handoffs && args==QStringList{"--goto",path+":7"},"problem launch");
            return;
        }
        const QString wrong=QString::fromStdWString((root/"Missing Editor.exe").wstring());
        const QString custom=QString::fromStdWString((root/L"普通 CodeWriter.exe").wstring());
        auto open=[&](bool fromConsole) {
            if (fromConsole) console(name);
            else asset(scriptId);
        };
        for (bool fromConsole : {false,true})
        {
            const QString tag=fromConsole ? "console" : "assets";
            auto recover=[&](bool save) {
                QObject attempt;
                QTimer::singleShot(100,&attempt,[&] {
                    auto* d=QApplication::activeModalWidget();
                    if (!check(d && d->objectName()=="ScriptOpenFailure","failure dialog")) return;
                    auto* target=d->findChild<QLineEdit*>("ScriptOpenPath");
                    auto* line=d->findChild<QLabel*>("ScriptOpenLine");
                    check(target && target->isReadOnly() && target->text()==path &&
                        (fromConsole ? line && line->text().contains("4") : !line),"path and line");
                    if (save) check(shots.save(tag+"-failure",d->grab().toImage()),"failure screenshot");
                    QTimer::singleShot(80,&attempt,[&] {
                        auto* settings=QApplication::activeModalWidget();
                        if (!check(settings && settings->objectName()=="EditorSettingsDialog","tools page")) return;
                        auto* combo=settings->findChild<QComboBox*>("EditorSettingsScriptEditorMode");
                        auto* edit=settings->findChild<QLineEdit*>("EditorSettingsScriptEditorPath");
                        combo->setCurrentIndex(combo->findData("custom"));
                        edit->setText(custom);
                        if (save) check(shots.save(tag+"-settings",settings->grab().toImage()),"tools screenshot");
                        settings->findChild<QPushButton*>(save?"EditorSettingsClose":"EditorSettingsCancel")->click();
                    });
                    d->findChild<QPushButton*>("ScriptOpenTools")->click();
                    launch=save;
                    d->findChild<QPushButton*>(save?"ScriptOpenRetry":"ScriptOpenCancel")->click();
                });
                open(fromConsole);
            };
            setExternalScriptEditor("system");
            int before=handoffs;
            const int old=starts;
            recover(false);
            check(handoffs==before+1 && starts==old && externalScriptEditor()=="system","system once and cancel");
            setExternalScriptEditor("code");
            fallback=true;
            before=handoffs;
            open(fromConsole);
            check(starts==old && handoffs==before+1,"missing VS Code fallback");
            fallback=false;
            setExternalScriptEditor(wrong);
            before=handoffs;
            recover(true);
            check(externalScriptEditor()==custom && handoffs==before+1 && args==QStringList{path},"retry custom path only");
            launch=false;
        }
        launch=true;
        setExternalScriptEditor(QString::fromStdWString((root/"Code.exe").wstring()));
        problem(7);
        check(args==QStringList{"--goto",path+":7"},"problem line");
        const auto previous=starts;
        problem(999);
        problem(998,false);
        check(starts==previous,"stale line");
        QTimer::singleShot(100,&watchdog,[&] {
            auto* d=QApplication::activeModalWidget();
            if (!check(d && d->objectName()=="ScriptOpenFailure","missing file")) return;
            check(!d->findChild<QPushButton*>("ScriptOpenTools")->isEnabled(),"no editor for missing file");
            check(shots.save("missing",d->grab().toImage()),"missing screenshot");
            d->findChild<QPushButton*>("ScriptOpenCancel")->click();
        });
        console("Gone.lua");
        for (int entry=0;entry<3;++entry)
        {
            bool opened=false;
            QObject graphAttempt;
            QTimer::singleShot(180,&graphAttempt,[&] {
                for (auto* window : QApplication::topLevelWidgets())
                    if (auto* d=dynamic_cast<LogicGraphDialog*>(window); d && d->isVisible()) {
                        opened=entry!=2 || d->selectedNodeId()=="start";
                        if (entry==2) check(shots.save("graph",d->grab().toImage()),"graph screenshot");
                        d->close();
                        break;
                    }
            });
            if (entry==0) asset(graphId);
            else if (entry==1) console("Graph.lua");
            else {
                Arc::Scripting::LogicGraphResult failure;
                failure.node="start";
                failure.error="UI062";
                auto diag=Arc::Scripting::diagnosticRecord(failure,currentDiagnosticScope(),graphId,hash);
                Arc::Core::diagnostics().reconcile(currentDiagnosticScope(),Arc::Core::DiagnosticSystem::Graph,{diag});
                problemsPanel_->refreshFromHub();
                for (int i=0;i<problems->topLevelItemCount();++i) {
                    auto* item=problems->topLevelItem(i);
                    if (item->text(2).contains("UI062") && !item->text(2).startsWith("UI062 source")) {
                        problems->itemActivated(item,0);
                        break;
                    }
                }
            }
            check(opened && starts==previous,"graph internal");
        }
        data["systemRequests"]=handoffs;
    };
    run();
    data["passed"]=passed;
    const bool written=Arc::Core::writeTextFileAtomic(report,data.dump(2));
    QApplication::exit(passed && written?0:3);
    return;
}
