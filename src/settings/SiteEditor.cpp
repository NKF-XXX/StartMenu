#include "SiteEditor.h"
#include "../Lang.h"
#include "../SearchExtras.h"
#include "../Settings.h"
#include "Components.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace
{
    QString hintText() { return TXT("Найдите на сайте слово test и скопируйте адрес страницы: вместо test подставится ваш запрос."); }
}

SiteEditor::SiteEditor()
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);
    m_list = new QVBoxLayout;
    m_list->setContentsMargins(0, 0, 0, 0);
    m_list->setSpacing(2);
    root->addLayout(m_list);

    m_new = new QWidget;
    auto* h = new QHBoxLayout(m_new);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    m_word = new QLineEdit;
    m_word->setPlaceholderText(TXT("Слово"));
    m_word->setAccessibleName(TXT("Слово"));
    m_word->setMaxLength(24);
    m_word->setFixedWidth(120);
    m_url = new QLineEdit;
    m_url->setPlaceholderText(QStringLiteral("https://github.com/search?q=test"));
    m_url->setAccessibleName(TXT("Адрес поиска на сайте"));
    m_url->setMaxLength(500);
    QPushButton* ok = actionButton(TXT("Добавить"));
    h->addWidget(m_word);
    h->addWidget(m_url, 1);
    h->addWidget(ok);
    root->addWidget(m_new);
    m_hint = new QLabel(hintText());
    m_hint->setObjectName(QStringLiteral("sub"));
    m_hint->setFont(SetUi::font(SetUi::Font::Small));
    m_hint->setWordWrap(true);
    root->addWidget(m_hint);

    connect(ok, &QPushButton::clicked, this, [this] { add(); });
    connect(m_word, &QLineEdit::returnPressed, m_url, qOverload<>(&QWidget::setFocus));
    connect(m_url, &QLineEdit::returnPressed, this, [this] { add(); });
    for (QLineEdit* f : {m_word, m_url})
        connect(f, &QLineEdit::textEdited, this, [this] { m_hint->setText(hintText()); });
    reload();
}

void SiteEditor::reload()
{
    const QStringList sites = Settings::get().searchSites;
    if (m_built && sites == m_shown)
        return;
    m_built = true;
    m_shown = sites;
    while (QLayoutItem* it = m_list->takeAt(0))
    {
        if (QWidget* w = it->widget())
        {
            w->hide();
            w->deleteLater();
        }
        delete it;
    }
    for (const QString& entry : sites)
    {
        const QString word = entry.section(QLatin1Char(' '), 0, 0), url = entry.section(QLatin1Char(' '), 1);
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 2, 0, 2);
        h->setSpacing(12);
        auto* name = new QLabel(word);
        name->setTextFormat(Qt::PlainText);
        name->setFont(SetUi::font(SetUi::Font::Body));
        auto* host = new QLabel(SearchExtras::siteName(url));
        host->setTextFormat(Qt::PlainText);
        host->setObjectName(QStringLiteral("sub"));
        host->setFont(SetUi::font(SetUi::Font::Small));
        host->setToolTip(url);
        QPushButton* del = actionButton(TXT("Убрать"));
        del->setAccessibleName(TXT("Убрать") + QLatin1Char(' ') + word);
        h->addWidget(name);
        h->addWidget(host);
        h->addStretch(1);
        h->addWidget(del);
        connect(del, &QPushButton::clicked, this, [this, entry] {
            Settings::get().searchSites.removeAll(entry);
            edited();
        });
        m_list->addWidget(row);
    }
    const bool room = sites.size() < SearchExtras::SitesMax;
    m_new->setVisible(room);
    m_hint->setVisible(room);
}

void SiteEditor::add()
{
    const QString word = m_word->text().trimmed().toLower(), url = SearchExtras::siteUrl(m_url->text());
    if (word.isEmpty() || word.contains(QLatin1Char(' ')))
    {
        m_hint->setText(TXT("Напишите одно слово без пробелов: с него будет начинаться поиск."));
        m_word->setFocus();
        return;
    }
    if (url.isEmpty())
    {
        m_hint->setText(TXT("В адресе нет слова test. Найдите на сайте test и скопируйте адрес целиком, с https://."));
        m_url->setFocus();
        return;
    }
    QStringList& sites = Settings::get().searchSites;
    const bool had = sites.removeIf([&word](const QString& e) { return e.section(QLatin1Char(' '), 0, 0) == word; }) > 0; // то же слово — новый адрес
    sites.append(word + QLatin1Char(' ') + url);
    m_word->clear();
    m_url->clear();
    m_hint->setText((had ? TXT("Слово «%1» уже было — адрес заменён.").arg(word) + QLatin1Char(' ') : QString())
                    + TXT("Готово. Напишите в поиске меню: %1 и запрос.").arg(word));
    edited();
}

void SiteEditor::edited()
{
    reload();
    if (onEdited)
        onEdited();
}
