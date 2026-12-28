#include "IslandEditor.h"

#include "../Ask.h"
#include "../Lang.h"
#include "../Settings.h"
#include "../Shell.h"
#include "../TaskbarModel.h"
#include "../UserIsland.h"
#include "Components.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace
{
class IconView : public QWidget
{
public:
    IconView(const QString& icon, const QString& dir) : m_icon(icon), m_dir(dir) { setFixedSize(24, 24); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        UserIsland::drawIcon(p, QRectF(4, 4, 16, 16), m_icon, m_dir, SetUi::pal().text);
    }

private:
    QString m_icon, m_dir;
};

QLabel* plain(const QString& text, SetUi::Font font, bool sub)
{
    auto* l = new QLabel(text);
    l->setTextFormat(Qt::PlainText); // названия и ошибки пишет чужой файл
    l->setFont(SetUi::font(font));
    l->setWordWrap(true);
    l->setMinimumWidth(0);
    if (sub)
        l->setObjectName(QStringLiteral("sub"));
    return l;
}

bool placed(const QString& folder)
{
    const QList<TaskbarItem>& items = Settings::get().taskbarItems;
    return std::any_of(items.cbegin(), items.cend(), [id = UserIsland::kindId(folder)](const TaskbarItem& it) { return it.widgetId == id; });
}
}

IslandEditor::IslandEditor()
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(SetUi::S8);
    m_list = new QVBoxLayout;
    m_list->setContentsMargins(0, 0, 0, 0);
    m_list->setSpacing(SetUi::S8);
    root->addLayout(m_list);

    auto* make = m_make = actionButton(TXT("Создать из образца"));
    auto* folder = actionButton(TXT("Открыть папку"));
    auto* guide = actionButton(TXT("Инструкция"));
    auto* line = new QHBoxLayout;
    line->setContentsMargins(0, SetUi::S4, 0, 0);
    line->setSpacing(SetUi::S8);
    for (QPushButton* b : {make, folder, guide})
        line->addWidget(b);
    line->addStretch(1);
    root->addLayout(line);
    connect(make, &QPushButton::clicked, this, [this, make] {
        QMenu menu(this);
        for (int i = 0; i < UserIsland::sampleCount(); ++i)
            connect(menu.addAction(UserIsland::sampleTitle(i) + QStringLiteral(" — ") + UserIsland::sampleDesc(i)), &QAction::triggered, this, [this, i] { addSample(i); });
        menu.exec(make->mapToGlobal(QPoint(0, make->height() + 4)));
    });
    connect(folder, &QPushButton::clicked, this, [] {
        UserIsland::guide(); // пустая папка ни о чём не говорит
        WinShell::open(QDir::toNativeSeparators(UserIsland::root()));
    });
    connect(guide, &QPushButton::clicked, this, [] { WinShell::open(QDir::toNativeSeparators(UserIsland::guide())); });

    m_poll = new QTimer(this);
    m_poll->setInterval(1000);
    connect(m_poll, &QTimer::timeout, this, [this] {
        if (key() != m_shown)
            reload();
    });
    reload();
}

void IslandEditor::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    if (key() != m_shown)
        reload();
    m_poll->start();
}

void IslandEditor::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    m_poll->stop();
}

QString IslandEditor::key() const
{
    QString out;
    const auto st = UserIsland::status();
    for (const UserIsland::Def& d : UserIsland::onDisk())
        out += d.id + QLatin1Char('|') + d.title + QLatin1Char('|') + d.icon + QLatin1Char('|') + d.error + QLatin1Char('|') + QString::number(int(UserIsland::trust(d.id)))
               + QString::number(placed(d.id)) + st.value(d.id).state + st.value(d.id).text + QLatin1Char('\n');
    return out;
}

void IslandEditor::reload()
{
    m_shown = key();
    if (UserIsland::enabled())
        UserIsland::rescan(); // виды в этом же процессе: каталог и список элементов
    if (QWidget* f = QApplication::focusWidget(); f && isAncestorOf(f) && f != m_make)
        m_make->setFocus(); // иначе фокус с пропавшей кнопки уходит в начало страницы, и она прыгает
    while (QLayoutItem* it = m_list->takeAt(0))
    {
        if (QWidget* w = it->widget())
        {
            w->hide();
            w->deleteLater(); // строку могла перестроить её же кнопка
        }
        delete it;
    }
    const QList<UserIsland::Def> defs = UserIsland::onDisk();
    for (const UserIsland::Def& d : defs)
    {
        QWidget* row = makeRow(d.id);
        m_list->addWidget(row);
        row->show();
    }
    if (defs.isEmpty())
        m_list->addWidget(plain(TXT("Пока пусто. Начните с образца: он сразу встанет на панель, и его можно править."), SetUi::Font::RowDesc, true));
}

QWidget* IslandEditor::makeRow(const QString& folder)
{
    const UserIsland::Def d = UserIsland::read(UserIsland::root() + QLatin1Char('/') + folder);
    const bool ask = UserIsland::trust(folder) == UserIsland::Trust::Ask, on = placed(folder);
    const UserIsland::Status st = UserIsland::status().value(folder);
    const bool fault = on && st.state == QLatin1String("fault");
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(SetUi::S8);
    h->addWidget(new IconView(d.icon, d.dir), 0, Qt::AlignVCenter);
    auto* names = new QVBoxLayout;
    names->setSpacing(0);
    names->addWidget(plain(d.title, SetUi::Font::RowTitle, false));
    names->addWidget(plain(!d.error.isEmpty() ? d.error
                           : ask              ? TXT("Не запускается, пока вы не разрешите")
                           : fault            ? st.text
                           : on               ? TXT("На панели")
                                              : TXT("Не на панели"),
                           SetUi::Font::RowDesc, true));
    h->addLayout(names, 1);
    const auto button = [&](const QString& text, bool primary, auto fn) {
        QPushButton* b = actionButton(text, primary);
        h->addWidget(b, 0, Qt::AlignVCenter);
        connect(b, &QPushButton::clicked, this, fn);
        return b;
    };
    if (ask && d.error.isEmpty())
        button(TXT("Посмотреть"), true, [this, folder] { askAllow(folder); });
    auto* more = button(QStringLiteral("⋯"), false, [] {});
    more->setAccessibleName(TXT("Ещё"));
    more->setToolTip(TXT("Ещё"));
    more->setFixedWidth(36);
    connect(more, &QPushButton::clicked, this, [this, more, folder, title = d.title] {
        QMenu menu(this);
        connect(menu.addAction(TXT("Открыть папку")), &QAction::triggered, this, [folder] { WinShell::open(QDir::toNativeSeparators(UserIsland::root() + QLatin1Char('/') + folder)); });
        QAction* log = menu.addAction(TXT("Журнал"));
        log->setEnabled(QFileInfo::exists(UserIsland::logFile(folder)));
        connect(log, &QAction::triggered, this, [folder] { WinShell::open(QDir::toNativeSeparators(UserIsland::logFile(folder))); });
        menu.addSeparator();
        connect(menu.addAction(TXT("Удалить")), &QAction::triggered, this, [this, folder, title] {
            if (!Ask::confirm(window(), TXT("Удалить «%1»?").arg(title), TXT("Папка островка уйдёт в корзину."), TXT("Удалить"), Ask::Kind::Danger))
                return;
            setPlaced(folder, false);
            if (!UserIsland::remove(folder))
                Ask::tell(window(), TXT("Свои островки"), TXT("Не удалось удалить: папка занята другой программой."));
            reload();
        });
        menu.exec(more->mapToGlobal(QPoint(0, more->height() + 4)));
    });
    auto* t = new Toggle;
    t->setChecked(on);
    t->setAccessibleName(d.title);
    h->addWidget(t, 0, Qt::AlignVCenter);
    connect(t, &Toggle::toggled, this, [this, folder](bool to) {
        setPlaced(folder, to);
        QTimer::singleShot(200, this, [this] { reload(); }); // переключатель доезжает
    });
    return w;
}

void IslandEditor::setPlaced(const QString& folder, bool on)
{
    if (placed(folder) == on)
        return;
    Settings& s = Settings::get();
    const QString id = UserIsland::kindId(folder);
    if (on)
        s.taskbarItems.append({Taskbar::newInstanceId(s.taskbarItems, id), id, 1, 2, 0}); // справа, отдельной плашкой
    else
        for (int i = int(s.taskbarItems.size()) - 1; i >= 0; --i)
            if (s.taskbarItems[i].widgetId == id)
                Taskbar::removeAt(s.taskbarItems, i);
    s.taskbarItemsSet = true;
    if (onEdited)
        onEdited();
}

void IslandEditor::addSample(int i)
{
    const QString folder = UserIsland::create(i);
    if (folder.isEmpty())
    {
        Ask::tell(window(), TXT("Свои островки"), TXT("Не удалось создать островок."));
        return;
    }
    UserIsland::rescan();
    setPlaced(folder, true);
    reload();
}

std::unique_ptr<QDialog> IslandEditor::askDialog(QWidget* parent, const QString& folder)
{
    const UserIsland::Def d = UserIsland::read(UserIsland::root() + QLatin1Char('/') + folder);
    auto dlg = std::make_unique<Ask::Window>(parent, TXT("Разрешить «%1»?").arg(d.title));
    dlg->setFixedWidth(640);
    QVBoxLayout* v = dlg->body();
    v->addWidget(plain(TXT("Сценарий сможет делать на компьютере всё то же, что и вы: открывать программы, читать файлы, выходить в интернет. Разрешайте, только если доверяете автору."),
                       SetUi::Font::Body, true));
    if (!d.run.isEmpty())
        v->addWidget(plain(TXT("Запускает: %1").arg(UserIsland::startsWith(d)), SetUi::Font::Body, false));
    const QStringList files = UserIsland::files(folder);
    v->addWidget(plain(TXT("Файлы: %1").arg(files.mid(0, 12).join(QStringLiteral(", ")) + (files.size() > 12 ? QStringLiteral(" … +%1").arg(files.size() - 12) : QString())), SetUi::Font::RowDesc, true));
    auto* code = new QPlainTextEdit;
    code->setReadOnly(true);
    code->setPlainText(UserIsland::contents(folder));
    code->setFixedHeight(300);
    code->setLineWrapMode(QPlainTextEdit::WidgetWidth); // длинная строка не должна прятать хвост за краем
    QFont mono(QStringLiteral("Consolas"));
    mono.setPixelSize(12);
    code->setFont(mono);
    code->setAccessibleName(TXT("Что внутри"));
    const SetUi::Palette& p = SetUi::pal();
    code->setStyleSheet(QStringLiteral("QPlainTextEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 6px; font-family: Consolas; font-size: 12px; }")
                            .arg(p.window.name(), p.text.name(), p.cardBorder.name()));
    v->addWidget(code);
    auto* h = new QHBoxLayout;
    h->setContentsMargins(0, SetUi::S8, 0, 0);
    h->setSpacing(SetUi::S8);
    h->addStretch(1);
    auto* ok = actionButton(TXT("Разрешить"), true);
    auto* no = actionButton(TXT("Отмена"));
    h->addWidget(ok);
    h->addWidget(no);
    v->addLayout(h);
    QObject::connect(ok, &QPushButton::clicked, dlg.get(), &QDialog::accept);
    QObject::connect(no, &QPushButton::clicked, dlg.get(), &QDialog::reject);
    no->setDefault(true); // Enter чужое не разрешает
    no->setFocus();
    return dlg;
}

void IslandEditor::askAllow(const QString& folder)
{
    const QString seen = UserIsland::fingerprint(folder); // до показа: подменят, пока читают, — не разрешится
    if (seen.isEmpty())
    {
        Ask::tell(window(), TXT("Свои островки"), TXT("Папка слишком большая: больше 200 файлов или 20 МБ."));
        return;
    }
    if (askDialog(window(), folder)->exec() != QDialog::Accepted)
        return;
    UserIsland::allow(folder, seen);
    m_make->setFocus();
    setPlaced(folder, true);
    if (onEdited)
        onEdited(); // панель перечитает доверие
    reload();
}
