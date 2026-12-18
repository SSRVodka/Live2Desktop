#include "gui/chatBox.h"
#include "gui/messagebubble.h"
#include "gui/popup.h"
#include "modules/sessionAdapter.h"
#include "utils/consts.h"
#include <QMessageBox>
#include <QPropertyAnimation>
#include <QSequentialAnimationGroup>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>
using namespace interaction;


ChatBox::ChatBox(SessionAdapter& adapter, QWidget* parent) : QDialog(parent), adapter(adapter) {
    setupUi(this);
    auto* panel = new QWidget;
    messages = new QVBoxLayout(panel);
    messages->setAlignment(Qt::AlignTop);
    messages->setContentsMargins(5, 5, 5, 5);
    scrollArea->setWidget(panel);
    scrollArea->setWidgetResizable(true);
    connect(&adapter, &SessionAdapter::stateChanged, this, &ChatBox::refresh);
    refresh();

    auto* popup = new Popup(tr("🎉 Welcome to %1! 🎉").arg(appName), this);
    auto* animation = new QSequentialAnimationGroup(this);
    auto* enter = new QPropertyAnimation(popup, "geometry");
    auto* leave = new QPropertyAnimation(popup, "geometry");
    const QRect hidden(0, 0, width(), 0), visible(0, 0, width(), popupHeight);
    enter->setDuration(scrollInDuration);
    enter->setStartValue(hidden);
    enter->setEndValue(visible);
    leave->setDuration(scrollOutDuration);
    leave->setStartValue(visible);
    leave->setEndValue(hidden);
    animation->addAnimation(enter);
    animation->addPause(defaultDuration);
    animation->addAnimation(leave);
    animation->start();
}

MessageBubble* ChatBox::append(const QString& text, const QString& role) {
    auto* bubble = new MessageBubble(text, QDateTime::currentDateTime(), role, this);
    messages->addWidget(bubble);
    return bubble;
}

void ChatBox::refresh() {
    const auto& state = adapter.session.state();
    const bool generating = state.generation != Generation::Idle;
    const bool recording = state.capture == Capture::Recording;
    inputEdit->setEnabled(state.ready());
    sendBtn->setEnabled(state.ready() || generating);
    sendBtn->setText(generating ? tr("Cancel") : tr("Send"));
    recordBtn->setEnabled(state.capture==Capture::Idle || (recording && state.microphone == Input::Dialog));
    recordBtn->setText(recording                                ? tr("Stop")
                       : state.capture == Capture::Transcribing ? tr("Wait")
                                                                : tr("Record"));
    configBtn->setEnabled(state.ready());

    if (displayed != state.history.size()) {
        pending = nullptr;
        while (auto* item = messages->takeAt(0)) {
            delete item->widget();
            delete item;
        }
        displayed = state.history.size();
        for (size_t i = displayed > 100 ? displayed - 100 : 0; i < displayed; ++i) {
            const auto& message = state.history[i];
            QString text = QString::fromStdString(message.text);
            if (message.role == "tool")
                text = tr("Tool result %1").arg(QString::fromStdString(message.toolId));
            else if (!message.calls.empty())
                text = tr("Calling tools…");
            append(text, QString::fromStdString(message.role));
        }
    }

    QString status = QString::fromStdString(state.transcript.empty()?state.error:state.transcript);
    if (generating && state.generation != Generation::Tools)
        status = state.partial.empty() ? tr("Waiting for reply…") : QString::fromStdString(state.partial);
    if (status.isEmpty()) {
        delete pending;
        pending = nullptr;
    } else if (pending)
        pending->setText(status);
    else
        pending = append(status, "assistant");
    QTimer::singleShot(0, this, [this] {
        auto* bar = scrollArea->verticalScrollBar();
        bar->setValue(bar->maximum());
    });
}

void ChatBox::on_sendBtn_clicked() {
    if (adapter.session.state().generation != Generation::Idle) {
        adapter.session.cancel();
        return;
    }
    if (adapter.session.submit(inputEdit->toPlainText().toStdString())) inputEdit->clear();
}

void ChatBox::on_configBtn_clicked() {
    QMessageBox::information(
        this, appName, tr("Use /say followed by text to speak it, or /clear to clear the conversation."));
}

void ChatBox::on_recordBtn_clicked() { adapter.session.toggleRecording(Input::Dialog); }
