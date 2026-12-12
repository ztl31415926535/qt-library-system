#pragma once
#include "catalog.h"
#include <QComboBox>
#include <functional>
#include <QDialog>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QMenu>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>

namespace Catalog {
// Paths use '/' as the hierarchy separator, keeping existing flat categories compatible.
class CategoryPicker : public QComboBox {
public:
    explicit CategoryPicker(QWidget *parent=nullptr):QComboBox(parent){}
    std::function<void()> changed;
    void showPopup() override {
        QDialog dialog(this); dialog.setWindowTitle(QStringLiteral("选择分类（右键维护）"));
        dialog.resize(420,480);
        auto *layout=new QVBoxLayout(&dialog);
        auto *tree=new QTreeWidget; tree->setHeaderHidden(true); tree->setObjectName("categoryTree");
        layout->addWidget(tree);
        Service service(true);
        auto reload=[&] {
            tree->clear();
            auto *all=new QTreeWidgetItem(tree,{QStringLiteral("全部分类")}); all->setData(0,Qt::UserRole,QString());
            auto *none=new QTreeWidgetItem(tree,{QStringLiteral("未分类")}); none->setData(0,Qt::UserRole,QStringLiteral("#none"));
            QStringList names; const auto error=service.categories(names);
            if(!error.isEmpty()){QMessageBox::warning(&dialog,QStringLiteral("读取失败"),error);return;}
            QHash<QString,QTreeWidgetItem*> items;
            for(const auto &path:names){ QString key; QTreeWidgetItem *parent=nullptr;
                for(const auto &part:path.split('/')){
                    key=key.isEmpty()?part:key+'/'+part;
                    if(!items.contains(key)){
                        auto *item=parent?new QTreeWidgetItem(parent,{part}):new QTreeWidgetItem(tree,{part});
                        item->setData(0,Qt::UserRole,key);items.insert(key,item);
                    } parent=items[key];
                }
            } tree->expandAll();
        };
        reload(); tree->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tree,&QTreeWidget::customContextMenuRequested,&dialog,[&](QPoint point){
            auto *item=tree->itemAt(point); QString path=item?item->data(0,Qt::UserRole).toString():QString();
            if(path=="#none")path.clear();
            QMenu menu; auto *add=menu.addAction(QStringLiteral("新增分类"));
            if(item) tree->setCurrentItem(item); else {tree->clearSelection();tree->setCurrentItem(nullptr);}
            auto *child=path.isEmpty()?nullptr:menu.addAction(QStringLiteral("新增子分类"));
            auto *rename=path.isEmpty()?nullptr:menu.addAction(QStringLiteral("重命名"));
            auto *remove=path.isEmpty()?nullptr:menu.addAction(QStringLiteral("删除分类"));
            auto *action=menu.exec(tree->viewport()->mapToGlobal(point)); if(!action)return;
            QString error;
            if(action==remove){if(QMessageBox::question(&dialog,QStringLiteral("删除分类"),QStringLiteral("删除 %1？有图书或子分类时不能删除。").arg(path))!=QMessageBox::Yes)return;error=service.deleteCategory(path);}
            else {bool ok=false;const auto name=QInputDialog::getText(&dialog,action->text(),QStringLiteral("分类名称（不含 /）"),QLineEdit::Normal,action==rename?path.section('/',-1):QString(),&ok).trimmed();
                if(!ok)return;if(name.contains('/')||name.isEmpty()){QMessageBox::warning(&dialog,QStringLiteral("名称无效"),QStringLiteral("请输入名称，不能包含 /。"));return;}
                const auto prefix=action==child?path:action==rename && path.contains('/')?path.section('/',0,-2):QString();
                const auto target=prefix.isEmpty()?name:prefix+'/'+name;
                error=action==rename?service.renameCategory(path,target):service.addCategory(target);
            }
            if(!error.isEmpty())QMessageBox::warning(&dialog,QStringLiteral("无法完成"),error);reload();
        });
        connect(tree,&QTreeWidget::itemClicked,&dialog,[&](QTreeWidgetItem *item,int){
            const auto path=item->data(0,Qt::UserRole).toString();
            if(path=="#none")setCurrentIndex(1);else{int index=findData(path);if(index<0){addItem(path,path);index=count()-1;}setCurrentIndex(index);}dialog.accept();
        });
        auto *done=new QPushButton(QStringLiteral("完成"));layout->addWidget(done);connect(done,&QPushButton::clicked,&dialog,&QDialog::accept);
        dialog.exec(); if(changed)changed();
    }
};
}
