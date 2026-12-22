#pragma once
#include <nlohmann/json.hpp>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QStackedWidget>
#include <functional>
#include <cmath>
#include <cstdint>
#include <vector>

class LogicGraphValueEditor final : public QWidget
{
public:
    using Json=nlohmann::json;
    LogicGraphValueEditor(const Json& initial,std::function<void(Json)> changed,QWidget* parent=nullptr,bool vectorOnly=false)
        :QWidget(parent),changed_(std::move(changed))
    {
        auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
        type_=new QComboBox(this);type_->addItems({QString::fromUtf8("文本"),QString::fromUtf8("数字"),QString::fromUtf8("布尔"),"vec2","vec3","vec4"});layout->addWidget(type_);
        stack_=new QStackedWidget(this);layout->addWidget(stack_);
        text_=new QLineEdit(this);stack_->addWidget(text_);
        number_=spin();stack_->addWidget(number_);
        boolean_=new QComboBox(this);boolean_->addItems({"false","true"});stack_->addWidget(boolean_);
        for(int count=2;count<=4;++count){auto* row=new QWidget(this);auto* bar=new QHBoxLayout(row);bar->setContentsMargins(0,0,0,0);for(int i=0;i<count;++i){auto* field=spin();vectors_[count-2].push_back(field);bar->addWidget(field);}stack_->addWidget(row);}
        int kind=0;
        if(initial.is_boolean()){kind=2;boolean_->setCurrentIndex(initial.get<bool>()?1:0);}
        else if(initial.is_number()){kind=1;number_->setValue(initial.get<double>());}
        else if(initial.is_object() && initial.contains("x")){const int count=initial.contains("w")?4:initial.contains("z")?3:2;kind=count+1;const char* keys[]={"x","y","z","w"};for(int i=0;i<count;++i)vectors_[count-2][i]->setValue(initial.value(keys[i],0.0));}
        else if(initial.is_string())text_->setText(QString::fromStdString(initial.get<std::string>()));
        type_->setCurrentIndex(kind);stack_->setCurrentIndex(kind);type_->setVisible(!vectorOnly);
        connect(type_,&QComboBox::currentIndexChanged,this,[this](int index){stack_->setCurrentIndex(index);commit();});
        connect(text_,&QLineEdit::editingFinished,this,[this](){commit();});
        connect(number_,&QDoubleSpinBox::editingFinished,this,[this](){commit();});
        connect(boolean_,&QComboBox::currentIndexChanged,this,[this](){commit();});
        for(const auto& row:vectors_)for(auto* field:row)connect(field,&QDoubleSpinBox::editingFinished,this,[this](){commit();});
    }
private:
    QDoubleSpinBox* spin(){auto* field=new QDoubleSpinBox(this);field->setRange(-1e12,1e12);field->setDecimals(6);return field;}
    void commit(){
        const int kind=type_->currentIndex();Json value;
        if(kind==0)value=text_->text().toStdString();else if(kind==1){const double number=number_->value();value=std::trunc(number)==number?Json(static_cast<std::int64_t>(number)):Json(number);}
        else if(kind==2)value=boolean_->currentIndex()==1;
        else {value=Json::object();const char* keys[]={"x","y","z","w"};for(int i=0;i<kind-1;++i)value[keys[i]]=vectors_[kind-3][i]->value();}
        changed_(value);
    }
    std::function<void(Json)> changed_;
    QComboBox* type_=nullptr;QStackedWidget* stack_=nullptr;QLineEdit* text_=nullptr;QDoubleSpinBox* number_=nullptr;QComboBox* boolean_=nullptr;
    std::vector<QDoubleSpinBox*> vectors_[3];
};
