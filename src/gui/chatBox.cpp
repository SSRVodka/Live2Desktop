#include "chatBox.h"
#include "theme.h"
#include "shortcuts.h"
#include "transcript.h"
#include "config/settings.h"
#include "modules/sessionAdapter.h"
#include "utils/platformWindowManager.h"
#include "config/paths.h"
#include <QApplication>
#include <QAbstractTextDocumentLayout>
#include <QStyle>
#include <QBuffer>
#include <QFileDialog>
#include <QImageReader>
#include <QInputMethodEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QShortcut>
#include <QVBoxLayout>
using namespace agent;

namespace {
enum Glyph { More, Attach, Mic, Arrow, Stop, Remove, Chat };
QPixmap symbol(Glyph glyph, QColor ink, int size = 22) {
    QPixmap pix(size * 2, size * 2);
    pix.fill(Qt::transparent);
    pix.setDevicePixelRatio(2);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(size / 24., size / 24.);
    p.setPen(QPen(ink, 1.85, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    switch (glyph) {
    case More:
        p.setBrush(ink);
        p.setPen(Qt::NoPen);
        for (int i : {5, 12, 19})
            p.drawEllipse(QPointF(i, 12), 1.6, 1.6);
        break;
    case Attach: {
        QPainterPath path;
        path.moveTo(20, 11);
        path.lineTo(11, 20);
        path.cubicTo(5, 26, -2, 17, 4, 11);
        path.lineTo(13, 2);
        path.cubicTo(17, -2, 23, 4, 19, 8);
        path.lineTo(10, 17);
        path.cubicTo(8, 19, 5, 16, 7, 14);
        path.lineTo(15, 6);
        p.drawPath(path);
        break;
    }
    case Mic:
        p.drawRoundedRect(QRectF(9, 2, 6, 12), 3, 3);
        p.drawArc(QRectF(5, 4, 14, 14), 180 * 16, 180 * 16);
        p.drawLine(12, 18, 12, 22);
        p.drawLine(9, 22, 15, 22);
        break;
    case Arrow:
        p.drawLine(12, 20, 12, 4);
        p.drawLine(5, 11, 12, 4);
        p.drawLine(12, 4, 19, 11);
        break;
    case Stop:
        p.setBrush(ink);
        p.drawRoundedRect(QRectF(6, 6, 12, 12), 2, 2);
        break;
    case Remove:
        p.drawLine(6, 6, 18, 18);
        p.drawLine(6, 18, 18, 6);
        break;
    case Chat: {
        QPainterPath path;
        path.moveTo(5, 17);
        path.cubicTo(-2, 10, 4, 3, 12, 3);
        path.cubicTo(25, 3, 25, 20, 12, 20);
        path.lineTo(9, 19.5);
        path.lineTo(4, 22);
        path.closeSubpath();
        p.drawPath(path);
        p.drawLine(8, 10, 16, 10);
        p.drawLine(8, 14, 13, 14);
        break;
    }
    }
    return pix;
}
QToolButton* button(const QString& label) {
    auto* b = new QToolButton;
    b->setFixedSize(36, 36);
    b->setIconSize({21, 21});
    b->setToolTip(label);
    b->setAccessibleName(label);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}
} // namespace

ChatBox::ChatBox(SessionAdapter& owner, QWidget* parent) : QDialog(parent), adapter(owner) {
    auto& themes = ThemeManager::instance();
    setWindowTitle(tr("Chat"));
    setMinimumSize(310, 380);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 14);
    root->setSpacing(0);
    auto* header = new QHBoxLayout;
    header->setContentsMargins(18, 11, 14, 11);
    conversationsButton = button(tr("Conversations"));
    conversationsButton->setObjectName("conversations");
    conversationsButton->setVisible(!adapter.conversations().empty());
    connect(conversationsButton, &QToolButton::clicked, this, &ChatBox::manageConversations);
    header->addWidget(conversationsButton);
    auto* details = new QVBoxLayout;
    details->setSpacing(3);
    title = new QLabel;
    title->setObjectName("conversationTitle");
    title->setTextFormat(Qt::PlainText);
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    status = new QLabel;
    status->setObjectName("muted");
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    details->addWidget(title);
    details->addWidget(status);
    header->addLayout(details, 1);
    menuButton = button(tr("Chat options"));
    auto* menu = new QMenu(menuButton);
    if (!adapter.conversations().empty()) {
        menu->addAction(tr("New conversation"), this, &ChatBox::newConversation);
        newChatKey = new QShortcut(this);
        newChatKey->setAutoRepeat(false);
        connect(newChatKey, &QShortcut::activated, this, &ChatBox::newConversation);
        menu->addAction(tr("Conversations…"), this, &ChatBox::manageConversations);
        menu->addSeparator();
    }
    menu->addAction(tr("Service settings"), this, [this] { settings::edit(this); });
    themes.addMenu(menu);
    menuButton->setMenu(menu);
    menuButton->setPopupMode(QToolButton::InstantPopup);
    header->addWidget(menuButton);
    root->addLayout(header);
    auto* line = new QFrame;
    line->setObjectName("divider");
    line->setFixedHeight(1);
    root->addWidget(line);
    transcript = new Transcript(adapter.session(), this);
    root->addWidget(transcript, 1);
    empty = new QWidget;
    auto* welcome = new QVBoxLayout(empty);
    welcome->setContentsMargins(24, 8, 24, 8);
    welcome->setSpacing(10);
    welcome->addStretch();
    emblem = new QLabel;
    emptyTitle = new QLabel;
    emptyText = new QLabel;
    emptyText->setObjectName("muted");
    for (auto* label : {emblem, emptyTitle, emptyText}) {
        label->setAlignment(Qt::AlignCenter);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        welcome->addWidget(label);
    }
    if (!adapter.acceptsText()) {
        auto* config = new QPushButton(tr("Service settings"));
        config->setAutoDefault(false);
        config->setCursor(Qt::PointingHandCursor);
        connect(config, &QPushButton::clicked, this, [this] { settings::edit(this); });
        welcome->addWidget(config, 0, Qt::AlignHCenter);
    }
    welcome->addStretch();
    root->addWidget(empty, 1);

    notice = new QLabel;
    notice->setTextFormat(Qt::PlainText);
    notice->setWordWrap(true);
    notice->setTextInteractionFlags(Qt::TextSelectableByMouse);
    notice->setContentsMargins(20, 7, 20, 4);
    notice->setMaximumHeight(92);
    root->addWidget(notice);
    auto* footer = new QHBoxLayout;
    footer->setContentsMargins(14, 8, 14, 0);
    auto* composer = new QFrame;
    composer->setObjectName("composer");
    auto* layout = new QVBoxLayout(composer);
    layout->setSpacing(5);
    layout->setContentsMargins(9, 9, 9, 8);
    attachmentBar = new QWidget;
    auto* preview = new QHBoxLayout(attachmentBar);
    preview->setContentsMargins(6, 0, 0, 4);
    thumbnail = new QLabel;
    preview->addWidget(thumbnail);
    removeButton = button(tr("Remove image"));
    removeButton->setObjectName("removeImage");
    preview->addWidget(removeButton);
    preview->addStretch();
    layout->addWidget(attachmentBar);
    inputEdit = new QTextEdit;
    inputEdit->setObjectName("draft");
    inputEdit->setAcceptRichText(false);
    inputEdit->setTabChangesFocus(true);
    inputEdit->setPlaceholderText(adapter.acceptsText()     ? tr("Message or /command…")
                                  : adapter.speechEnabled() ? tr("Type a /command…")
                                                            : tr("Chat is offline"));
    inputEdit->setAccessibleName(tr("Message"));
    inputEdit->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    inputEdit->installEventFilter(this);
    commandPopup = new QListWidget(this);
    commandPopup->setObjectName("commandSuggestions");
    commandPopup->setFocusPolicy(Qt::NoFocus);
    commandPopup->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    commandPopup->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    commandPopup->hide();
    connect(commandPopup, &QListWidget::itemClicked, this, [this] { applySuggestion(); });
    layout->addWidget(inputEdit);
    auto* actions = new QHBoxLayout;
    actions->setSpacing(4);
    attachButton = button(tr("Attach image"));
    attachButton->setObjectName("attachImage");
    recordBtn = button(tr("Record"));
    sendBtn = button(tr("Send"));
    sendBtn->setObjectName("send");
    actions->addWidget(attachButton);
    actions->addStretch();
    actions->addWidget(recordBtn);
    actions->addWidget(sendBtn);
    layout->addLayout(actions);
    footer->addWidget(composer);
    root->addLayout(footer);

    connect(&themes, &ThemeManager::changed, this, &ChatBox::restyle);
    conversationId = QString::fromStdString(adapter.session().id());
    connect(&adapter, &SessionAdapter::conversationChanged, this, &ChatBox::switchConversation);
    connect(&adapter, &SessionAdapter::conversationsChanged, this, &ChatBox::updateTitle);
    connect(&adapter, &SessionAdapter::conversationDeleted, this, [this](const QString& id) { drafts.remove(id); });
    connect(&adapter, &SessionAdapter::stateChanged, this, &ChatBox::refresh);
    connect(inputEdit, &QTextEdit::textChanged, this, &ChatBox::updateComposer);
    connect(inputEdit->document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this,
            [this](QSizeF size) {
                int line = inputEdit->fontMetrics().lineSpacing();
                inputEdit->setFixedHeight(qBound(line + 10, int(size.height() + 2), line * 5 + 10));
            });
    connect(sendBtn, &QToolButton::clicked, this, &ChatBox::send);
    connect(attachButton, &QToolButton::clicked, this, &ChatBox::attach);
    attachKey = new QShortcut(this);
    attachKey->setAutoRepeat(false);
    connect(attachKey, &QShortcut::activated, attachButton, &QToolButton::click);
    reloadShortcuts();
    connect(removeButton, &QToolButton::clicked, this, [this] {
        attachment.clear();
        thumbnail->clear();
        updateComposer();
    });
    connect(recordBtn, &QToolButton::clicked, this,
            [this] { adapter.session().toggleRecording(Input::Dialog); });
    connect(qApp, &QCoreApplication::aboutToQuit, this, &ChatBox::saveGeometrySetting);

    auto area = (parent ? parent->screen() : QGuiApplication::primaryScreen())->availableGeometry();
    resize(QSize(420, 720).boundedTo(area.size()));
    auto geometry = paths::state().value("chat/geometry").toByteArray();
    if (!geometry.isEmpty() && restoreGeometry(geometry)) {
        auto* display = QGuiApplication::screenAt(this->geometry().center());
        setGeometry(
            PlatformWindowManager::visible(this->geometry(), display ? display->availableGeometry() : area));
    }
    character = tr("Assistant");
    restyle();
    if (inputEdit->isEnabled())
        inputEdit->setFocus();
}
void ChatBox::switchConversation() {
    if (!inputEdit->toPlainText().isEmpty() || !attachment.isEmpty())
        drafts.insert(conversationId, {inputEdit->toPlainText(), attachment});
    conversationId = QString::fromStdString(adapter.session().id());
    auto draft = drafts.take(conversationId);
    composing = false;
    attachment = draft.image;
    thumbnail->clear();
    if (!attachment.isEmpty())
        thumbnail->setPixmap(QPixmap::fromImage(QImage::fromData(attachment).scaled(
            80, 54, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    inputEdit->setPlainText(draft.text);
    inputEdit->moveCursor(QTextCursor::End);
    auto* next = new Transcript(adapter.session(), this);
    delete layout()->replaceWidget(transcript, next);
    delete transcript;
    transcript = next;
    updateTitle();
    refresh();
    inputEdit->setFocus();
}
void ChatBox::saveGeometrySetting() {
    if (!isMinimized())
        paths::state().setValue("chat/geometry", saveGeometry());
}
void ChatBox::hideEvent(QHideEvent* event) {
    saveGeometrySetting();
    QDialog::hideEvent(event);
}
void ChatBox::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    updateTitle();
}
void ChatBox::updateTitle() {
    auto text = adapter.title();
    if (text.isEmpty())
        text = character;
    title->setText(title->fontMetrics().elidedText(text, Qt::ElideRight, title->width()));
    title->setToolTip(text);
}
void ChatBox::setCharacter(const QString& name) {
    character = name;
    updateTitle();
    refresh();
}
void ChatBox::restyle() {
    const auto& t = ThemeManager::instance().current();
    auto font = qApp->font();
    font.setPixelSize(t.fontSize + 2);
    font.setWeight(QFont::DemiBold);
    title->setFont(font);
    emptyTitle->setFont(font);
    font.setPixelSize(qMax(12, t.fontSize - 2));
    font.setWeight(QFont::Normal);
    status->setFont(font);
    conversationsButton->setIcon(symbol(Chat, t.text));
    menuButton->setIcon(symbol(More, t.text));
    attachButton->setIcon(symbol(Attach, t.secondaryText));
    removeButton->setIcon(symbol(Remove, t.secondaryText));
    emblem->setPixmap(symbol(Chat, t.accent, 42));
    inputEdit->setFixedHeight(qBound(inputEdit->fontMetrics().lineSpacing() + 10,
                                     int(inputEdit->document()->size().height() + 2),
                                     inputEdit->fontMetrics().lineSpacing() * 5 + 10));
    updateTitle();
    transcript->restyle();
    refresh();
}
void ChatBox::reloadShortcuts() {
    const auto keys = Shortcuts::load();
    if (newChatKey)
        newChatKey->setKey(keys.newChat);
    attachKey->setKey(keys.attach);
    attachButton->setToolTip(keys.attach.isEmpty() ? tr("Attach image")
        : tr("Attach image (%1)").arg(keys.attach.toString(QKeySequence::NativeText)));
    ctrlEnter = keys.ctrlEnter;
    updateComposer();
}
void ChatBox::updateComposer() {
    const auto& state = adapter.session().state();
    bool generating = state.generation != Generation::Idle || state.userToolPending;
    bool draft = !inputEdit->toPlainText().trimmed().isEmpty() || !attachment.isEmpty();
    bool stop = generating || (state.playback != Playback::Idle && !draft);
    bool enabled = state.ready() && (adapter.acceptsText() || adapter.speechEnabled());
    bool focusDraft = enabled && !inputEdit->isEnabled() && isActiveWindow();
    inputEdit->setEnabled(enabled);
    if (focusDraft)
        inputEdit->setFocus();
    attachButton->setEnabled(enabled && adapter.acceptsImages());
    attachmentBar->setVisible(!attachment.isEmpty());
    sendBtn->setEnabled(stop || (enabled && draft));
    const auto& t = ThemeManager::instance().current();
    sendBtn->setIcon(symbol(stop ? Stop : Arrow, t.onAccent()));
    auto action = generating ? tr("Cancel reply") : stop ? tr("Stop speech")
        : ctrlEnter ? tr("Send (Ctrl+Enter)") : tr("Send (Enter)");
    sendBtn->setToolTip(action);
    sendBtn->setAccessibleName(action);
    updateSuggestions();
}
void ChatBox::updateSuggestions() {
    if (!commandPopup || !inputEdit->isEnabled()) {
        if (commandPopup) commandPopup->hide();
        return;
    }
    const auto text = inputEdit->toPlainText();
    if (!text.startsWith('/') || text.contains('\n')) {
        commandPopup->hide();
        return;
    }
    const auto items = adapter.session().commandSuggestions(text.toStdString());
    commandPopup->clear();
    for (const auto& item : items)
        commandPopup->addItem(QString::fromStdString(item));
    if (items.empty()) {
        commandPopup->hide();
        return;
    }
    commandPopup->setCurrentRow(0);
    const int height = qMin(int(commandPopup->sizeHintForRow(0) * items.size() + 8), 180);
    const auto origin = inputEdit->mapTo(this, QPoint(0, 0));
    commandPopup->setGeometry(origin.x(), qMax(0, origin.y() - height - 2), inputEdit->width(), height);
    commandPopup->show();
    commandPopup->raise();
}
void ChatBox::applySuggestion() {
    if (!commandPopup || !commandPopup->currentItem())
        return;
    inputEdit->setPlainText(commandPopup->currentItem()->text());
    inputEdit->moveCursor(QTextCursor::End);
    commandPopup->hide();
    inputEdit->setFocus();
}
void ChatBox::refresh() {
    const auto& state = adapter.session().state();
    transcript->sync();
    bool started = transcript->model()->rowCount() > 0;
    transcript->setVisible(started);
    empty->setVisible(!started);
    emptyTitle->setText(adapter.acceptsText() ? tr("Start a conversation") : tr("Chat is offline"));
    emptyText->setText(adapter.acceptsText() ? tr("Write a message below to get started.")
                                             : tr("Add a chat service and restart to begin a conversation."));
    bool recording = state.capture == Capture::Recording;
    recordBtn->setEnabled(adapter.captureEnabled() && (state.capture == Capture::Idle ||
                                                       (recording && state.microphone == Input::Dialog)));
    const auto& t = ThemeManager::instance().current();
    recordBtn->setIcon(symbol(recording ? Stop : Mic, recording ? t.error : t.secondaryText));
    auto action = recording                  ? tr("Stop recording")
                  : adapter.captureEnabled() ? tr("Record")
                                             : tr("Speech recognition unavailable");
    recordBtn->setToolTip(action);
    recordBtn->setAccessibleName(action);
    QString activity = adapter.acceptsText() || adapter.captureEnabled() || adapter.speechEnabled()
                           ? tr("Ready")
                           : tr("Offline");
    if (state.capture == Capture::Transcribing)
        activity = tr("Transcribing…");
    else if (recording)
        activity = tr("Recording…");
    else if (adapter.session().usingTools())
        activity = tr("Using tools…");
    else if (state.generation != Generation::Idle)
        activity = tr("Thinking…");
    if (state.playback == Playback::Playing)
        activity = adapter.session().usingTools() ? tr("Speaking and using tools") : tr("Speaking");
    else if (state.playback == Playback::Synthesizing)
        activity = tr("Preparing speech…");
    status->setText(adapter.conversations().empty() ? activity : activity + "  /  " + character);
    const auto failure = adapter.error();
    bool error = !failure.isEmpty();
    auto role = error ? "notice" : "muted";
    if (notice->objectName() != role) {
        notice->setObjectName(role);
        notice->style()->unpolish(notice);
        notice->style()->polish(notice);
    }
    notice->setText(error ? failure : QString::fromStdString(state.transcript));
    notice->setVisible(!notice->text().isEmpty());
    updateComposer();
}
bool ChatBox::eventFilter(QObject* obj, QEvent* event) {
    if (obj == inputEdit) {
        if (event->type() == QEvent::InputMethod)
            composing = !static_cast<QInputMethodEvent*>(event)->preeditString().isEmpty();
        if (event->type() == QEvent::KeyPress) {
            auto* key = static_cast<QKeyEvent*>(event);
            if (commandPopup && commandPopup->isVisible()) {
                if (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up) {
                    const auto delta = key->key() == Qt::Key_Down ? 1 : -1;
                    const auto row = qBound(0, commandPopup->currentRow() + delta, commandPopup->count() - 1);
                    commandPopup->setCurrentRow(row);
                    return true;
                }
                if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Return ||
                    key->key() == Qt::Key_Enter) {
                    applySuggestion();
                    return true;
                }
                if (key->key() == Qt::Key_Escape) {
                    commandPopup->hide();
                    return true;
                }
            }
            if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
                (key->modifiers() & ~Qt::KeypadModifier) == (ctrlEnter ? Qt::ControlModifier : Qt::NoModifier)) {
                if (!composing && !key->isAutoRepeat())
                    sendBtn->click();
                return true;
            }
        }
    }
    return QDialog::eventFilter(obj, event);
}
void ChatBox::send() {
    const auto& state = adapter.session().state();
    auto text = inputEdit->toPlainText().toStdString();
    if (state.generation != Generation::Idle ||
        (state.playback != Playback::Idle && inputEdit->toPlainText().trimmed().isEmpty() &&
         attachment.isEmpty())) {
        adapter.session().cancel();
        return;
    }
    std::vector<Frame> parts;
    if (!attachment.isEmpty())
        parts.push_back({Modality::Image, attachment.toStdString(), 0, 0, "image/png"});
    if (adapter.session().submit(text, std::move(parts))) {
        attachment.clear();
        thumbnail->clear();
        inputEdit->clear();
        updateComposer();
    }
}
void ChatBox::attach() {
    auto file = QFileDialog::getOpenFileName(this, tr("Attach image"), {}, tr("Images (*.png *.jpg *.jpeg)"));
    if (file.isEmpty())
        return;
    QImageReader reader(file);
    reader.setAutoTransform(true);
    auto size = reader.size();
    if (size.width() > 1536 || size.height() > 1536)
        reader.setScaledSize(size.scaled(1536, 1536, Qt::KeepAspectRatio));
    auto image = reader.read();
    if (image.isNull()) {
        QMessageBox::warning(this, tr("Attach image"), tr("Cannot read this image."));
        return;
    }
    QBuffer out(&attachment);
    out.open(QIODevice::WriteOnly | QIODevice::Truncate);
    image.save(&out, "PNG");
    thumbnail->setPixmap(
        QPixmap::fromImage(image.scaled(80, 54, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    updateComposer();
}
