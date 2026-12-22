#pragma once
#include <Arc/Core/Diagnostics.h>
#include <Arc/Scripting/ScriptEngine.h>
#include <Arc/Scripting/LogicGraph.h>
#include <algorithm>
namespace Arc::Scripting {
[[nodiscard]] inline Core::Diagnostic diagnosticRecord(const ScriptDiagnostic& source,const Core::DiagnosticScope& scope) {
    Core::Diagnostic d;d.scope=scope;d.system=source.callback=="physics"?Core::DiagnosticSystem::Physics:Core::DiagnosticSystem::Scripting;
    d.code=d.system==Core::DiagnosticSystem::Physics?Core::DiagnosticCode::PhysicsRejected:Core::DiagnosticCode::ScriptFailed;
    d.severity=source.severity==ScriptDiagnosticSeverity::Info?Core::DiagnosticSeverity::Info:
        source.severity==ScriptDiagnosticSeverity::Warning?Core::DiagnosticSeverity::Warning:Core::DiagnosticSeverity::Error;
    d.location.entity=source.entity;d.location.asset=source.scriptAsset;d.location.scriptInstance=source.scriptInstance;
    d.location.source=source.sourceName;d.location.line=static_cast<std::uint32_t>(std::min<std::size_t>(source.line,UINT32_MAX));
    d.message=source.message;d.repeats=source.repeatCount;
    d.scriptStack=source.stackTrace;d.detailCode=static_cast<int>(source.kind);d.resolved=source.resolved;
    d.stage=source.kind==ScriptDiagnosticKind::Compile||source.kind==ScriptDiagnosticKind::Source?Core::DiagnosticStage::Validate:
        source.kind==ScriptDiagnosticKind::Runtime?Core::DiagnosticStage::Apply:Core::DiagnosticStage::None;
    d.disposition=source.kind==ScriptDiagnosticKind::Runtime?Core::DiagnosticDisposition::Isolated:Core::DiagnosticDisposition::Rejected;
    if(d.severity==Core::DiagnosticSeverity::Info){d.code=Core::DiagnosticCode::Message;d.disposition=Core::DiagnosticDisposition::None;}
    if(d.system==Core::DiagnosticSystem::Physics){d.disposition=Core::DiagnosticDisposition::Rejected;d.stage=Core::DiagnosticStage::Validate;}
    d.recommendation="Inspect the reported source or entity; fix the cause before retrying";return d;
}
[[nodiscard]] inline Core::Diagnostic diagnosticRecord(const LogicGraphResult& source,const Core::DiagnosticScope& scope,Core::Uuid script,std::string revision={}) {
    Core::Diagnostic d;d.scope=scope;d.system=Core::DiagnosticSystem::Graph;d.code=Core::DiagnosticCode::InvalidData;d.stage=Core::DiagnosticStage::Validate;
    d.location.asset=script;d.location.graphNode=source.node;d.location.sourceRevision=std::move(revision);d.message=source.error;
    d.disposition=Core::DiagnosticDisposition::Rejected;d.recommendation="Repair the reported graph node before compiling";return d;
}
}
