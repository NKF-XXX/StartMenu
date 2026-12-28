#include "CityEditor.h"
#include "../Cities.h"
#include "../Lang.h"
#include "../SettingsWindow.h"
#include "Components.h"
#include "../widgets/HttpCancel.h"
#include "../widgets/WeatherWidget.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCompleter>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSet>
#include <QStandardItemModel>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

CityListEditor::CityListEditor()
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);
    m_list = new QVBoxLayout;
    m_list->setContentsMargins(0, 0, 0, 0);
    m_list->setSpacing(2);
    root->addLayout(m_list);

    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(TXT("Найти город…"));
    m_search->setAccessibleName(TXT("Найти город…"));
    m_search->setMaximumWidth(360);
    m_search->installEventFilter(this);
    root->addWidget(m_search);
    m_hint = new QLabel(this);
    m_hint->setObjectName(QStringLiteral("sub"));
    m_hint->setFont(SetUi::font(SetUi::Font::Small));
    m_hint->setWordWrap(true);
    root->addWidget(m_hint);
    setHint();
    m_delay = new QTimer(this);
    m_delay->setSingleShot(true);
    m_delay->setInterval(350);
    connect(m_delay, &QTimer::timeout, this, [this] { searchOnline(); });

    m_model = new QStandardItemModel(this);
    m_completer = new QCompleter(m_model, this);
    // Отбирает Cities::search (по-русски, латиницей, по поясу), подсказчик только показывает
    m_completer->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
    m_completer->setMaxVisibleItems(10);
    m_search->setCompleter(m_completer);
    connect(m_completer, qOverload<const QModelIndex&>(&QCompleter::activated), this, [this](const QModelIndex& i) { add(i.data(Qt::UserRole).toString()); });
    connect(m_search, &QLineEdit::textEdited, this, [this] {
        refill();
        m_completer->complete();
        if (m_http)
            m_http->cancel();
        setHint();
        if (!Cities::geoPlan(m_search->text(), Lang::current().left(2)).queries.isEmpty())
            m_delay->start();
        else
            m_delay->stop();
    });
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        const QString text = m_search->text().trimmed();
        if (text.isEmpty())
            return;
        for (int i = 0; i < m_model->rowCount(); ++i)
            if (m_model->item(i)->text() == text) // выбрали стрелками: в поле — сама подсказка
                return add(m_model->item(i)->data(Qt::UserRole).toString());
        if (const QList<Cities::Hit> hits = Cities::search(text); !hits.isEmpty())
            add(hits.first().entry);
    });
    reload();
}

CityListEditor::~CityListEditor()
{
    if (m_http)
        m_http->cancel();
}

void CityListEditor::setHint(const QString& state)
{
    m_hint->setText(state.isEmpty() ? TXT("Можно найти любой город мира. Поиск идёт через open-meteo.com: туда отправляется только набранное название.") : state);
}

void CityListEditor::searchOnline()
{
    const Cities::GeoPlan plan = Cities::geoPlan(m_search->text(), Lang::current().left(2));
    if (plan.queries.isEmpty() || QCoreApplication::arguments().value(1).startsWith(QLatin1String("--selftest")))
        return;
    m_http = std::make_shared<HttpCancel>();
    setHint(TXT("Ищу в интернете…"));
    const QPointer<CityListEditor> guard(this);
    QThread* t = QThread::create([guard, plan, http = m_http] {
        QList<Cities::Hit> hits;
        bool ok = false;
        for (const Cities::GeoQuery& q : plan.queries)
        {
            QByteArray json;
            const bool got = WeatherWidget::findCity(*http, q.name, q.lang, json);
            if (http->cancelled() || (!got && !ok)) // нет связи — остальные запросы не ждём
                break;
            ok = ok || got;
            hits += Cities::fromGeo(json);
            if (!plan.all && !hits.isEmpty())
                break;
        }
        QMetaObject::invokeMethod(
            qApp, [guard, http, ok, hits] {
                if (!guard || http->cancelled())
                    return;
                QStandardItemModel* model = guard->m_model;
                QSet<QString> have;
                for (int i = 0; i < model->rowCount(); ++i)
                    have.insert(model->item(i)->data(Qt::UserRole).toString());
                // Дописываем в конец: строка, на которую уже навели, не уезжает
                bool added = false;
                for (const Cities::Hit& h : hits)
                    if (!have.contains(h.entry))
                    {
                        auto* it = new QStandardItem(h.label);
                        it->setData(h.entry, Qt::UserRole);
                        model->appendRow(it);
                        have.insert(h.entry);
                        added = true;
                    }
                guard->setHint(!ok                      ? TXT("Нет связи с интернетом: показаны города из встроенного списка.")
                               : model->rowCount() == 0 ? TXT("Такой город не нашёлся. Проверьте название.")
                                                        : QString());
                if (added && guard->m_search->hasFocus())
                    guard->m_completer->complete(); // подогнать высоту списка
            },
            Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

void CityListEditor::refill()
{
    m_model->clear();
    for (const Cities::Hit& h : Cities::search(m_search->text()))
    {
        auto* it = new QStandardItem(h.label);
        it->setData(h.entry, Qt::UserRole);
        m_model->appendRow(it);
    }
}

void CityListEditor::reload()
{
    const QStringList entries = Settings::get().clockZones;
    if (m_built && entries == m_shown)
        return; // перечитали настройки, а список тот же — не сбиваем правку названия
    m_built = true;
    m_shown = entries;
    while (QLayoutItem* it = m_list->takeAt(0))
    {
        if (QWidget* w = it->widget())
        {
            w->hide();
            w->deleteLater();
        }
        delete it;
    }
    for (const QString& entry : entries)
    {
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 2, 0, 2);
        h->setSpacing(8);
        const QString zone = Cities::zoneOf(entry), title = Cities::title(entry);
        auto* name = new QLineEdit(title);
        name->setMaxLength(Cities::NameMax);
        name->setFixedWidth(220);
        name->setFont(SetUi::font(SetUi::Font::Body));
        name->setAccessibleName(TXT("Название"));
        name->setToolTip(TXT("Название можно изменить"));
        h->addWidget(name);
        auto* utc = new QLabel(Cities::utcText(zone));
        utc->setObjectName(QStringLiteral("sub"));
        utc->setFont(SetUi::font(SetUi::Font::Small));
        h->addWidget(utc);
        h->addStretch(1);
        QPushButton* del = actionButton(TXT("Убрать"));
        del->setAccessibleName(TXT("Убрать") + QLatin1Char(' ') + title);
        h->addWidget(del);
        connect(del, &QPushButton::clicked, this, [this, entry] {
            Settings::get().clockZones.removeAll(entry);
            edited();
        });
        connect(name, &QLineEdit::editingFinished, this, [this, name, entry, zone, title] {
            if (!name->isModified() || name->text().simplified() == title)
                return;
            name->setModified(false);
            QStringList& list = Settings::get().clockZones;
            const qsizetype i = list.indexOf(entry);
            const QString next = Cities::make(zone, name->text());
            if (i < 0 || next == entry || list.contains(next))
                return;
            list[i] = next;
            QTimer::singleShot(0, this, [this] { edited(); }); // строку с этим полем заменим после события
        });
        m_list->addWidget(row);
    }
    m_search->setVisible(entries.size() < Cities::Max);
    m_hint->setVisible(entries.size() < Cities::Max);
}

void CityListEditor::edited()
{
    reload();
    if (onEdited)
        onEdited();
}

void CityListEditor::add(const QString& entry)
{
    m_delay->stop();
    if (m_http)
        m_http->cancel();
    setHint();
    QTimer::singleShot(0, m_search, &QLineEdit::clear); // поле заполняется подсказчиком уже после нас
    QStringList& list = Settings::get().clockZones;
    if (entry.isEmpty() || list.contains(entry) || list.size() >= Cities::Max)
        return;
    list.append(entry);
    edited();
}

// Поиск по всем поясам строится при обращении к полю: их несколько сотен
bool CityListEditor::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_search && e->type() == QEvent::MouseButtonPress)
        QTimer::singleShot(0, this, [this] {
            refill();
            m_completer->complete();
        });
    return QWidget::eventFilter(o, e);
}
