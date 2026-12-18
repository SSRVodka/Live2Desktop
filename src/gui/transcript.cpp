#include "transcript.h"
#include "theme.h"
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QCache>
#include <QClipboard>
#include <QDateTime>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
using namespace agent;

namespace {
struct Row {
    uint64_t id = 0;
    QString text, time, tool;
    bool user = false, expanded = false;
    int height = 0;
    std::string status;
    QVector<QImage> images;
    void appendImages(const std::vector<Frame>& parts) {
        for (const auto& frame : parts) {
            if (frame.kind != Modality::Image)
                continue;
            auto image =
                QImage::fromData(reinterpret_cast<const uchar*>(frame.bytes.data()), int(frame.bytes.size()));
            if (image.isNull())
                continue;
            if (image.width() > 800 || image.height() > 600)
                image = image.scaled(800, 600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            images.append(image);
        }
    }
};
Row present(const Message& message) {
    Row row;
    row.id = message.id;
    row.user = message.role == "user";
    auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(message.timestamp.time_since_epoch()).count();
    row.time = QDateTime::fromMSecsSinceEpoch(ms).toString("HH:mm");
    row.text = QString::fromStdString(message.text);
    if (message.role == "tool") {
        row.status = message.toolStatus;
        row.tool = QObject::tr("%1 (%2) %3")
                       .arg(QString::fromStdString(message.toolName), QString::fromStdString(message.toolId),
                            QString::fromStdString(row.status));
    }
    if (!message.calls.empty()) {
        QStringList names;
        for (const auto& call : message.calls) {
            names << QString::fromStdString(call.name);
            row.text += "\n" + QString::fromStdString(call.arguments);
        }
        row.tool = QObject::tr("Tool: %1").arg(names.join(", "));
    }
    row.appendImages(message.attachments);
    return row;
}
// Only explicit session attachments may supply images.
struct Document final : QTextDocument {
    QVariant loadResource(int, const QUrl&) override { return {}; }
};
struct Layout {
    Document doc;
    QRect box;
    QVector<QRect> images;
    int height = 0;
};
} // namespace

class ChatModel final : public QAbstractListModel {
  public:
    using QAbstractListModel::QAbstractListModel;
    QVector<Row> items;
    int completed = 0, offset = 0;
    static constexpr int pageSize = 100;
    void loadEarlier(const Session& session) {
        if (!offset || items.empty())
            return;
        auto page = session.page(items.front().id, pageSize);
        int added = int(page.size());
        if (!added)
            return;
        beginInsertRows({}, 0, added - 1);
        items.insert(0, added, Row{});
        for (int i = 0; i < added; ++i)
            items[i] = present(page[i]);
        offset -= added;
        completed += added;
        endInsertRows();
    }
    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : items.size();
    }
    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::AccessibleTextRole))
            return {};
        auto& row = items.at(index.row());
        return row.tool.isEmpty() ? row.text : row.tool;
    }
    void toggle(int i) {
        items[i].expanded = !items[i].expanded;
        emit dataChanged(index(i), index(i));
    }
    void sync(const SessionState& state) {
        // Convert only the newest page on attachment. Live updates append to that page.
        int total = int(state.history.size());
        if (total <= offset && !items.empty()) {
            beginRemoveRows({}, 0, items.size() - 1);
            items.clear();
            completed = 0;
            endRemoveRows();
        }
        if (items.empty())
            offset = qMax(0, total - pageSize);
        int count = total - offset;
        auto partial = QString::fromStdString(state.visibleReply());
        bool streaming = !partial.isEmpty() || !state.images.empty();
        // Completed messages are immutable. Only a cancelled suffix or /clear can shrink history.
        if (count != completed || (!streaming && items.size() > count)) {
            int keep = qMin(completed, count);
            if (count > completed && items.size() > keep) {
                items[keep] = present(state.history[offset + keep]);
                emit dataChanged(index(keep), index(keep));
                ++keep;
            }
            if (items.size() > keep) {
                beginRemoveRows({}, keep, items.size() - 1);
                items.resize(keep);
                endRemoveRows();
            }
            if (count > keep) {
                beginInsertRows({}, keep, count - 1);
                for (int i = keep; i < count; ++i)
                    items.append(present(state.history[offset + i]));
                endInsertRows();
            }
            completed = count;
        }
        for (int i = count - 1; i >= 0 && state.history[offset + i].role == "tool"; --i) {
            if (items[i].status == state.history[offset + i].toolStatus)
                continue;
            auto updated = present(state.history[offset + i]);
            updated.expanded = items[i].expanded;
            items[i] = std::move(updated);
            emit dataChanged(index(i), index(i));
        }
        if (!streaming)
            return;
        bool fresh = items.size() == count;
        if (fresh) {
            beginInsertRows({}, count, count);
            items.append(Row{});
        }
        auto& item = items.last();
        if (!fresh && size_t(item.images.size()) == state.images.size() && item.text == partial)
            return;
        item.text = partial;
        if (size_t(item.images.size()) != state.images.size()) {
            item.images.clear();
            item.appendImages(state.images);
        }
        if (fresh)
            endInsertRows();
        else
            emit dataChanged(index(count), index(count));
    }
};

class BubbleDelegate final : public QStyledItemDelegate {
  public:
    Transcript& view;
    ChatModel& model;
    mutable QCache<int, Layout> layouts{160};
    QPersistentModelIndex selection;
    int anchor = 0, cursor = 0;
    BubbleDelegate(Transcript& view, ChatModel& model)
        : QStyledItemDelegate(&view), view(view), model(model) {
        connect(&model, &ChatModel::dataChanged, this, [this](const QModelIndex& index) {
            this->model.items[index.row()].height = 0;
            layouts.remove(index.row());
            emit sizeHintChanged(index);
        });
        connect(&model, &ChatModel::rowsAboutToBeRemoved, this, [this](const QModelIndex&, int from, int to) {
            for (int i = from; i <= to; ++i)
                layouts.remove(i);
        });
    }
    Layout& layout(int i) const {
        if (auto* cached = layouts.object(i))
            return *cached;
        auto* result = new Layout;
        auto& l = *result;
        auto& row = model.items.at(i);
        const auto& theme = ThemeManager::instance().current();
        int width = view.viewport()->width();
        int maxWidth = qMax(50, qMin(640, int((width - 32) * 0.88)) - 28);
        l.doc.setDocumentMargin(0);
        l.doc.setDefaultFont(view.font());
        auto option = l.doc.defaultTextOption();
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        l.doc.setDefaultTextOption(option);
        if (!row.tool.isEmpty()) {
            auto title = (row.expanded ? QStringLiteral("▾  ") : QStringLiteral("▸  ")) + row.tool;
            l.doc.setPlainText(title + (row.expanded ? "\n" + row.text.trimmed() : ""));
        } else if (row.user)
            l.doc.setPlainText(row.text);
        else {
            l.doc.setMarkdown(row.text,
                              QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) |
                                  QTextDocument::MarkdownNoHTML);
            for (auto block = l.doc.begin(); block.isValid(); block = block.next()) {
                if (block.blockFormat().nonBreakableLines()) {
                    QTextCursor c(block);
                    QTextBlockFormat format;
                    format.setNonBreakableLines(false);
                    c.mergeBlockFormat(format);
                }
            }
        }
        l.doc.setTextWidth(maxWidth);
        int inner = qMin(maxWidth, int(l.doc.idealWidth() + 1));
        for (auto& image : row.images)
            inner = qMax(inner, qMin(image.width(), maxWidth));
        l.doc.setTextWidth(inner);
        int y = l.doc.isEmpty() ? 0 : int(l.doc.size().height() + 1);
        for (auto& image : row.images) {
            auto size = image.size().boundedTo(QSize(inner, 300));
            if (y)
                y += 8;
            l.images.append(QRect(QPoint(0, y), image.size().scaled(size, Qt::KeepAspectRatio)));
            y += l.images.last().height();
        }
        l.box = QRect(row.user ? width - inner - 44 : 16, 6, inner + 28, y + 22);
        l.height = l.box.bottom() + (row.time.isEmpty() ? 8 : theme.fontSize + 15);
        layouts.insert(i, result);
        return l;
    }
    void invalidate() {
        layouts.clear();
        for (auto& row : model.items)
            row.height = 0;
    }
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& idx) const override {
        auto& row = model.items[idx.row()];
        if (!row.height)
            row.height = layout(idx.row()).height;
        return {view.viewport()->width(), row.height};
    }
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        auto& row = model.items.at(idx.row());
        auto& l = layout(idx.row());
        const auto& t = ThemeManager::instance().current();
        p->save();
        p->setClipRect(opt.rect);
        p->translate(opt.rect.topLeft());
        p->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        p->setPen(Qt::NoPen);
        p->setBrush(row.user ? t.userBubble : t.assistantBubble);
        p->drawRoundedRect(l.box, t.radius, t.radius);
        QFont small = view.font();
        small.setPixelSize(qMax(11, t.fontSize - 3));
        p->setFont(small);
        p->setPen(t.secondaryText);
        p->drawText(QRect(l.box.x() + 4, l.box.bottom() + 4, l.box.width() - 8, t.fontSize + 3),
                    row.user ? Qt::AlignRight : Qt::AlignLeft, row.time);
        p->translate(l.box.topLeft() + QPoint(14, 11));
        QAbstractTextDocumentLayout::PaintContext context;
        context.palette = view.palette();
        context.palette.setColor(QPalette::Text, row.tool.isEmpty() || row.expanded ? t.text : t.accent);
        if (selection == idx && anchor != cursor) {
            QAbstractTextDocumentLayout::Selection range;
            range.cursor = QTextCursor(&l.doc);
            range.cursor.setPosition(qMin(anchor, l.doc.characterCount() - 1));
            range.cursor.setPosition(qMin(cursor, l.doc.characterCount() - 1), QTextCursor::KeepAnchor);
            range.format.setBackground(t.accent);
            range.format.setForeground(t.onAccent());
            context.selections.append(range);
        }
        l.doc.documentLayout()->draw(p, context);
        for (int i = 0; i < l.images.size(); ++i)
            p->drawImage(l.images[i], row.images[i]);
        p->restore();
    }
    int position(const QModelIndex& index, QPoint pos) const {
        auto& l = layout(index.row());
        auto relative = pos - view.visualRect(index).topLeft() - l.box.topLeft() - QPoint(14, 11);
        return qMax(0, l.doc.documentLayout()->hitTest(relative, Qt::FuzzyHit));
    }
};

Transcript::Transcript(const Session& source, QWidget* parent)
    : QListView(parent), session(source), rows(new ChatModel(this)),
      bubbles(new BubbleDelegate(*this, *rows)) {
    setObjectName("conversation");
    setModel(rows);
    setItemDelegate(bubbles);
    setSelectionMode(NoSelection);
    setVerticalScrollMode(ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setResizeMode(Adjust);
    auto* bar = verticalScrollBar();
    connect(bar, &QScrollBar::rangeChanged, this, [this, bar](int, int max) {
        if (following)
            bar->setValue(max);
    });
    connect(bar, &QScrollBar::valueChanged, this, [this, bar](int value) {
        following = value >= bar->maximum() - 2;
        if (!following && value == 0 && rows->offset > 0) {
            auto anchor = QPersistentModelIndex(rows->index(0));
            bubbles->invalidate();
            rows->loadEarlier(session);
            scrollTo(anchor, PositionAtTop);
        }
    });
}
void Transcript::sync() {
    rows->sync(session.state());
}
void Transcript::restyle() {
    bubbles->invalidate();
    scheduleDelayedItemsLayout();
}
void Transcript::resizeEvent(QResizeEvent* event) {
    bubbles->invalidate();
    QListView::resizeEvent(event);
}
void Transcript::mousePressEvent(QMouseEvent* event) {
    auto idx = indexAt(event->pos());
    if (event->button() != Qt::LeftButton || !idx.isValid())
        return;
    auto& l = bubbles->layout(idx.row());
    auto local = event->pos() - visualRect(idx).topLeft();
    if (!rows->items.at(idx.row()).tool.isEmpty() && l.box.contains(local) && local.y() < l.box.top() + 36) {
        rows->toggle(idx.row());
        return;
    }
    bubbles->selection = idx;
    bubbles->cursor = bubbles->anchor = bubbles->position(idx, event->pos());
    dragging = true;
    viewport()->update();
}
void Transcript::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging || !bubbles->selection.isValid())
        return;
    bubbles->cursor = bubbles->position(bubbles->selection, event->pos());
    viewport()->update();
}
void Transcript::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        mouseMoveEvent(event);
        dragging = false;
    }
}
void Transcript::copy(bool whole) {
    if (!bubbles->selection.isValid())
        return;
    auto i = bubbles->selection.row();
    QString text = rows->items.at(i).text;
    if (!whole && bubbles->cursor != bubbles->anchor) {
        auto plain = bubbles->layout(i).doc.toPlainText();
        text = plain.mid(qMin(bubbles->anchor, bubbles->cursor), qAbs(bubbles->cursor - bubbles->anchor));
    }
    QApplication::clipboard()->setText(text);
}
void Transcript::keyPressEvent(QKeyEvent* e) {
    if (e->matches(QKeySequence::Copy))
        copy(false);
    else
        QListView::keyPressEvent(e);
}
void Transcript::contextMenuEvent(QContextMenuEvent* event) {
    auto idx = indexAt(event->pos());
    if (!idx.isValid())
        return;
    if (idx != bubbles->selection) {
        bubbles->selection = idx;
        bubbles->cursor = bubbles->anchor = 0;
    }
    QMenu menu(this);
    if (bubbles->cursor != bubbles->anchor)
        menu.addAction(tr("Copy selection"), this, [this] { copy(false); });
    menu.addAction(tr("Copy message"), this, [this] { copy(true); });
    menu.exec(event->globalPos());
}
