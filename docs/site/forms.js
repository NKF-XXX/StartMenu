/* Формы отзыва, по одной на язык программы. Сменили сервис — меняем только здесь */
const FORMS = {
  en: ['English', 'peGeZq'], ru: ['Русский', 'Arxr90'], uk: ['Українська', '0VLVAN'], de: ['Deutsch', 'dblbgq'],
  fr: ['Français', '8NGN5x'], es: ['Español', 'M1L1yX'], it: ['Italiano', 'LDXDy1'], pt: ['Português', 'KpLpg7'],
  pl: ['Polski', 'BEZEgN'], tr: ['Türkçe', 'Arxr0k'], zh: ['中文', '6DRD9B'], ja: ['日本語', 'e5L5pO']
};
const formUrl = (lang, info) => 'https://tally.so/r/' + FORMS[lang][1] + '?info=' + encodeURIComponent(info);
const formEmbed = (lang, info) => formUrl(lang, info).replace('/r/', '/embed/') + '&hideTitle=1&alignLeft=1';
/* язык формы: явный, иначе язык браузера, иначе английский */
const formLang = l => [l, ...(navigator.languages || [navigator.language])].map(x => String(x || '').slice(0, 2).toLowerCase()).find(x => FORMS[x]) || 'en';
