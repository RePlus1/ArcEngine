#pragma once
#include <Arc/Scripting/ScriptEngine.h>
#include <QHeaderView>
#include <QTreeWidget>
#include <map>
#include <set>

class LogicGraphObservationView final : public QTreeWidget
{
public:
    explicit LogicGraphObservationView(QWidget* parent=nullptr):QTreeWidget(parent) {
        setObjectName("LogicGraphObservations");setHeaderLabels({QString::fromUtf8("实体 / 实例"),QString::fromUtf8("观察节点"),QString::fromUtf8("当前值与执行变量")});
        setRootIsDecorated(false);header()->setSectionResizeMode(2,QHeaderView::Stretch);hide();
    }
    void synchronize(const std::vector<Arc::Scripting::ScriptDiagnostic>& diagnostics) {
        setUpdatesEnabled(false);std::set<QString> live;
        for(const auto& d:diagnostics)if(d.kind==Arc::Scripting::ScriptDiagnosticKind::GraphObservation && d.repeatCount!=0) {
            const auto key=QString::fromStdString(d.projectSession.toString()+d.entity.toString()+d.scriptInstance.toString()+d.callback);
            live.insert(key);
            auto found=rows_.find(key);auto* row=found==rows_.end()?new QTreeWidgetItem(this):found->second;
            rows_[key]=row;row->setText(0,QString::fromStdString(d.entity.toString()+" / "+d.scriptInstance.toString()));
            row->setText(1,QString::fromStdString(d.callback));row->setText(2,QString::fromStdString(d.message));
            row->setToolTip(0,row->text(0));row->setToolTip(2,row->text(2));
        }
        for(auto it=rows_.begin();it!=rows_.end();)if(!live.contains(it->first)){delete it->second;it=rows_.erase(it);}else ++it;
        setVisible(!rows_.empty());setUpdatesEnabled(true);
    }
private:
    std::map<QString,QTreeWidgetItem*> rows_;
};
