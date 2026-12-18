#include "chatBox.h"
#include "modules/sessionAdapter.h"
#include <QInputDialog>
#include <QHeaderView>
#include <QTreeWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QSet>

void ChatBox::newConversation() {
    QSet<QString> names;
    for (const auto& item : adapter.conversations())
        names.insert(QString::fromStdString(item.title));
    QString title = tr("New chat");
    for (int n = 2; names.contains(title); ++n)
        title = tr("New chat %1").arg(n);
    try {
        adapter.create(title);
    } catch (const std::exception& e) {
        QMessageBox::warning(this, tr("New conversation"), QString::fromUtf8(e.what()));
    }
}

void ChatBox::manageConversations() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Conversations"));
    const int rows = qMin(10, int(adapter.conversations().size()));
    const int heightHint = 132 + rows * (fontMetrics().height() + 20);
    dialog.resize(qBound(320, width(), 480), qBound(240, heightHint, qBound(280, height() - 80, 540)));
    QVBoxLayout layout(&dialog);
    auto* create = new QPushButton(tr("New conversation"));
    create->setObjectName("newConversation");
    layout.addWidget(create);
    auto* list = new QTreeWidget;
    list->setObjectName("conversationList");
    list->setColumnCount(2);
    list->setHeaderHidden(true);
    list->setRootIsDecorated(false);
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setTextElideMode(Qt::ElideRight);
    layout.addWidget(list, 1);
    auto* actions = new QHBoxLayout;
    auto* rename = new QPushButton(tr("Rename"));
    auto* remove = new QPushButton(tr("Delete"));
    auto* open = new QPushButton(tr("Open"));
    rename->setObjectName("renameConversation");
    remove->setObjectName("deleteConversation");
    open->setObjectName("openConversation");
    actions->addWidget(rename);
    actions->addWidget(remove);
    actions->addStretch();
    actions->addWidget(open);
    layout.addLayout(actions);
    open->setDefault(true);

    auto selected = [list] { return list->currentItem()->data(0, Qt::UserRole).toString().toStdString(); };
    bool currentBusy = false;
    auto reload = [&] {
        currentBusy = adapter.busy(adapter.session().id());
        const auto id = list->currentItem() ? selected() : adapter.session().id();
        list->clear();
        QTreeWidgetItem* selectedRow = nullptr;
        for (const auto& item : adapter.conversations()) {
            auto* entry = new QTreeWidgetItem(list);
            const auto title = QString::fromStdString(item.title);
            entry->setData(0, Qt::UserRole, QString::fromStdString(item.id));
            entry->setText(0, title);
            entry->setSizeHint(0, QSize(0, list->fontMetrics().height() + 20));
            entry->setToolTip(0, title);
            const bool current = item.id == adapter.session().id();
            const bool busy = adapter.busy(item.id);
            if (current) {
                auto font = entry->font(0);
                font.setBold(true);
                entry->setFont(0, font);
            }
            entry->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            entry->setText(1, current ? (busy ? tr("Current, busy") : tr("Current"))
                              : busy  ? tr("Busy")
                                      : "");
            if (item.id == id || (!selectedRow && current))
                selectedRow = entry;
        }
        list->setCurrentItem(selectedRow);
    };
    auto updateActions = [&] { remove->setEnabled(list->currentItem() && !adapter.busy(selected())); };
    connect(list, &QTreeWidget::currentItemChanged, &dialog, updateActions);
    connect(&adapter, &SessionAdapter::conversationsChanged, &dialog, reload);
    connect(&adapter, &SessionAdapter::stateChanged, &dialog, [&] {
        if (currentBusy != adapter.busy(adapter.session().id()))
            reload();
    });
    reload();
    list->setFocus();
    connect(create, &QPushButton::clicked, &dialog, [&] {
        dialog.accept();
        newConversation();
    });
    connect(list, &QTreeWidget::itemActivated, open, &QPushButton::click, Qt::QueuedConnection);
    connect(open, &QPushButton::clicked, &dialog, [&] {
        try {
            adapter.select(selected());
            dialog.accept();
        } catch (const std::exception& e) {
            QMessageBox::warning(&dialog, tr("Open conversation"), QString::fromUtf8(e.what()));
        }
    });
    connect(rename, &QPushButton::clicked, &dialog, [&] {
        auto id = selected();
        bool ok = false;
        auto title = QInputDialog::getText(&dialog, tr("Rename conversation"), tr("Title"), QLineEdit::Normal,
                                           list->currentItem()->text(0), &ok);
        if (ok && !title.trimmed().isEmpty()) {
            try {
                adapter.rename(id, title);
            } catch (const std::exception& e) {
                QMessageBox::warning(&dialog, tr("Rename conversation"), QString::fromUtf8(e.what()));
            }
        }
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        auto id = selected();
        if (QMessageBox::question(&dialog, tr("Delete conversation"),
                                  tr("Permanently delete this conversation and its attachments?"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        try {
            adapter.remove(id);
        } catch (const std::exception& e) {
            QMessageBox::warning(&dialog, tr("Delete conversation"), QString::fromUtf8(e.what()));
        }
    });
    dialog.exec();
}
