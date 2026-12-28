#include "panel_ui.h"

namespace panel {

const char kPanelHtml[] = R"PANELHTML(<!doctype html>
<html lang="ru">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Панель устройства</title>
<script>
const systemLight = matchMedia('(prefers-color-scheme: light)');
let webTheme = 'auto';
try {
  const saved = localStorage.getItem('web-theme');
  if (['light','dark'].includes(saved)) webTheme = saved;
} catch {}
function paintWeb() {
  document.documentElement.dataset.webTheme = webTheme === 'auto' ? (systemLight.matches ? 'light' : 'dark') : webTheme;
}
paintWeb();
systemLight.addEventListener('change', paintWeb);
</script>
<style>
:root{color-scheme:dark;--bg:#111418;--card:#1b2027;--text:#e8edf2;--muted:#93a0ae;--accent:#4fa3ff;--border:#2a323c;--danger:#e25d5d;--ok:#52c41a}
:root[data-web-theme=light]{color-scheme:light;--accent:#1569bd;--ok:#26772c;--danger:#b13131;--bg:#f2f4f7;--card:#fff;--text:#1b2027;--muted:#5c6b7a;--border:#d8dee6}
header label.web-theme{flex-direction:row;gap:8px;align-items:center}
#tab-radio select:disabled{appearance:none;-webkit-appearance:none;opacity:1;color:var(--muted);-webkit-text-fill-color:var(--muted);background:transparent;border-color:transparent;cursor:default}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--text);font-family:system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;line-height:1.45}
header{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:16px 20px;border-bottom:1px solid var(--border);flex-wrap:wrap}
h1{font-size:18px;margin:0}
h2{font-size:16px;margin:0 0 12px}
nav{display:flex;gap:6px;padding:10px 20px;overflow-x:auto;border-bottom:1px solid var(--border)}
nav button{background:transparent;border:1px solid transparent;color:var(--muted);padding:8px 14px;border-radius:8px;cursor:pointer;font-size:14px;white-space:nowrap}
nav button.active{color:var(--text);border-color:var(--border);background:var(--card)}
main{max-width:960px;margin:0 auto;padding:18px 20px 48px}
.tab{display:none}.tab.active{display:block}
.card{background:var(--card);border:1px solid var(--border);border-radius:12px;padding:16px;margin-bottom:14px}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:10px 18px}
.row{display:flex;gap:10px;align-items:center;flex-wrap:wrap}
.row.between{justify-content:space-between}
#timers fieldset{margin:0;padding:0;border:0;min-width:0}
#timers .grid{grid-template-columns:repeat(auto-fit,minmax(min(100%,280px),1fr));gap:18px}
#timers input:disabled,#timers select:disabled{opacity:.45;cursor:default}
#timers .toggle{flex-direction:row;align-items:center;color:var(--text);font-size:14px;font-weight:600;margin-bottom:12px}
#timers .pair{display:grid;grid-template-columns:1fr 1fr;gap:12px}
#timers .pair label{min-width:0}
#timers .pair input{width:100%;min-height:38px}
#timers .hint{margin:8px 0}
#timers output{color:var(--text);font-variant-numeric:tabular-nums}
#timers .actions{border-top:1px solid var(--border);padding-top:12px;margin-top:8px}
label{display:flex;flex-direction:column;gap:5px;font-size:13px;color:var(--muted)}
input,select{background:var(--bg);color:var(--text);border:1px solid var(--border);border-radius:8px;padding:8px 10px;font-size:14px;min-width:0}
input[type=range]{padding:0;width:100%;accent-color:var(--accent)}
input[type=checkbox]{accent-color:var(--accent)}
button.btn{background:var(--accent);color:#fff;border:0;border-radius:8px;padding:9px 14px;font-size:14px;cursor:pointer}
button.btn.secondary{background:transparent;color:var(--text);border:1px solid var(--border)}
button.btn.danger{background:var(--danger)}
button.btn:disabled{opacity:.5;cursor:default}
.kv{display:flex;justify-content:space-between;gap:12px;padding:6px 0;border-bottom:1px solid var(--border);font-size:14px}
.kv:last-child{border-bottom:0}
.kv span:first-child{color:var(--muted)}
.pill{font-size:12px;padding:4px 10px;border-radius:999px;border:1px solid var(--border);color:var(--muted)}
.pill.ok{color:var(--ok);border-color:var(--ok)}
.pill.err{color:var(--danger);border-color:var(--danger)}
.hint{font-size:12px;color:var(--muted);margin:6px 0 0}
.station{display:flex;gap:10px;align-items:center;padding:10px 0;border-bottom:1px solid var(--border);flex-wrap:wrap}
.station:last-child{border-bottom:0}
.station .info{flex:1;min-width:180px}
.station .name{font-weight:600}
.station .url{font-size:12px;color:var(--muted);word-break:break-all}
#toast{position:fixed;left:50%;bottom:18px;transform:translateX(-50%) translateY(80px);background:var(--card);border:1px solid var(--border);padding:10px 16px;border-radius:10px;opacity:0;transition:.2s;max-width:90vw;z-index:10;box-shadow:0 8px 24px rgba(0,0,0,.35)}
#toast.show{transform:translateX(-50%);opacity:1}
#toast.err{border-color:var(--danger)}
@media (max-width:520px){header{padding:12px 14px}nav{padding:8px 14px}main{padding:14px}}
.ha-editor{display:grid;grid-template-columns:minmax(0,1fr) 212px;gap:16px;align-items:start;margin:14px 0}
@media(max-width:780px){.ha-editor{grid-template-columns:minmax(0,1fr)}}
#ha-display[data-theme=light]{--ha-ink:#006a51;--ha-tile:#eef4f7;background:#fff;color:#162c38}
#ha-display[data-theme=light] .stats{color:#506975}
#ha-display[data-theme=light] .cell{border-color:#c3d4dc}
#ha-display{--ha-ink:#5be7ae;--ha-tile:#1a2733;container-type:inline-size;background:#111a23;color:#ecf5f4;border-radius:15px;aspect-ratio:694/418;position:relative;user-select:none;overflow:hidden}
#ha-display .heading{position:absolute;left:2.59%;top:2%;width:60%;font:600 4.32cqw/1.4 system-ui}
#ha-display .stats{position:absolute;left:2.59%;top:12%;color:#8fa6b2;font-size:2.3cqw}
#ha-pager{position:absolute;right:2.59%;top:2.6%;display:flex;align-items:center;gap:1.7cqw;font-size:2.3cqw}
#ha-pager button{font:inherit;font-size:3.5cqw;width:6.9cqw;height:6.3cqw;border-radius:2cqw;padding:0;background:var(--ha-tile);color:inherit;border:0;cursor:pointer}
#ha-pager button:last-child{color:var(--ha-ink)}
#ha-grid{position:absolute;top:19.14%;left:2.59%;width:94.81%;height:77.03%}
#ha-grid>*{position:absolute;border-radius:1.73cqw}
#ha-grid .cell{border:1px dashed #314556}
.ha-tile{background:var(--ha-tile);padding:0 1.73cqw;cursor:grab;touch-action:none;display:flex;align-items:center;justify-content:space-between;font:400 2.3cqw/1.4 system-ui;color:inherit;border:none;text-align:left}
.ha-tile.with-icon{padding-left:5.76cqw}
.ha-tile .ha-symbol{position:absolute;left:1.73cqw;top:50%;transform:translateY(-50%);width:2.88cqw;height:2.88cqw;color:var(--ha-ink);pointer-events:none}
.ha-symbol{display:inline-block;width:20px;height:20px;background:currentColor;flex:none}
.power-field{min-width:0;overflow-wrap:anywhere}
.power-field summary{margin:5px 0}
.power-field summary span{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.power-field .ha-options button.btn{display:block;white-space:normal;text-align:left;width:100%;border:0}
.power-field small{display:block;font-size:12px;font-weight:400;color:var(--muted);overflow-wrap:anywhere}
.ha-picker{min-width:0;position:relative}
.ha-picker summary,.ha-picker button{display:flex;align-items:center;gap:9px;cursor:pointer;font-size:14px;text-align:left;color:var(--text);padding:9px;border-radius:8px}
.ha-picker summary{border:1px solid var(--border);background:var(--bg)}
.ha-picker summary:after{content:"▾";margin-left:auto}
.ha-picker summary::-webkit-details-marker{display:none}
.ha-picker[open] summary{border-color:var(--accent)}
.ha-menu{padding:6px;border:1px solid var(--border);border-radius:10px;background:var(--bg);margin-top:5px}
.ha-menu input{width:100%;margin:0 0 4px}
.ha-options{max-height:240px;overflow:auto;overscroll-behavior:contain}
.ha-picker button{width:100%;border:none;background:transparent;min-height:40px}
.ha-picker button:hover,.ha-picker button[aria-pressed=true]{color:var(--accent);background:color-mix(in srgb,var(--accent) 10%,transparent)}
.ha-tile span,.heading{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.ha-tile span:first-child{width:64%}.ha-tile span:nth-child(2){width:33%;text-align:right}
.ha-tile.stack{flex-direction:column;justify-content:center;align-items:start}
.ha-tile.stack span{width:100%;text-align:left}
.ha-tile.big span:nth-child(2){font-size:4.32cqw}
.ha-tile.chosen{outline:2px solid var(--ha-ink);outline-offset:-2px}
.ha-tile.invalid{outline:2px solid #ff7070}
.ha-tile i{position:absolute;right:0;bottom:0;width:22px;height:22px;cursor:nwse-resize;background:linear-gradient(135deg,transparent 57%,var(--ha-ink) 58% 65%,transparent 66% 73%,var(--ha-ink) 74% 80%,transparent 81%)}
#ha-edit{min-width:0;display:grid;gap:10px}
#ha-edit .row{gap:6px}#ha-edit .row label{flex:1;min-width:0}
#ha-edit button.btn{padding:8px 11px}
#ha-tabs{display:flex;gap:6px;flex-wrap:wrap}
#ha-tabs button{max-width:100%;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
#ha-bytes.over{color:var(--danger)}
</style>
</head>
<body>
<header>
  <h1 id="device-title">Панель устройства</h1>
  <label class="web-theme">Тема сайта
    <select id="web-theme"><option value="auto">Как в системе</option><option value="light">Светлая</option><option value="dark">Тёмная</option></select>
  </label>
  <span id="conn" class="pill">подключение…</span>
</header>
<nav>
  <button data-tab="device" class="active">Устройство</button>
  <button data-tab="ha">Home Assistant</button>
  <button data-tab="radio">Радио</button>
  <button data-tab="radar">Радар</button>
  <button data-tab="weather">Погода</button>
</nav>
<main>
<section id="tab-device" class="tab active">
  <div class="card">
    <h2>Управление</h2>
    <div class="grid">
      <label>Громкость <span id="volume-val">–</span><input id="volume" type="range" min="0" max="100" step="1"></label>
      <label>Яркость <span id="brightness-val">–</span><input id="brightness" type="range" min="1" max="100" step="1"></label>
      <label>Тема устройства
        <select id="theme"><option value="light">Светлая</option><option value="dark">Тёмная</option></select>
      </label>
    </div>
    <div class="row" style="margin-top:10px">
      <label style="flex-direction:row;align-items:center"><input id="mod-radio" type="checkbox"> Радио</label>
      <label style="flex-direction:row;align-items:center"><input id="mod-weather" type="checkbox"> Погода</label>
      <label style="flex-direction:row;align-items:center"><input id="mod-ha" type="checkbox"> Home Assistant</label>
    </div>
    <p class="hint">Выключенный модуль отвечает ошибкой на свои API и голосовые команды; станции, токены и город при этом сохраняются. Wake word включается отдельным переключателем ниже.</p>
    <p class="hint">Изменения применяются сразу и сохраняются в NVS. Тема применяется к экрану устройства.</p>
  </div>
  <form id="timers" class="card">
    <h2>Таймеры экрана</h2>
    <fieldset id="timer-fields" disabled>
      <div class="grid">
        <div>
          <label class="toggle"><input id="night-enabled" type="checkbox"> Тёмная тема по расписанию</label>
          <div class="pair">
            <label>Начало<input id="night-start" required type="time" value="21:00"></label>
            <label>Окончание<input id="night-end" required type="time" value="08:00"></label>
          </div>
          <p class="hint">В остальное время тема светлая. Ручной выбор действует до следующего переключения. Часовой пояс задаётся ниже.</p>
        </div>
        <div>
          <label class="toggle"><input id="idle-enabled" type="checkbox"> Яркость при бездействии</label>
          <div class="pair">
            <label>Через<input id="idle-delay" required type="number" min="1" max="1440" value="5"></label>
            <label>Единицы<select id="idle-unit"><option value="s">Секунды</option><option value="m" selected>Минуты</option></select></label>
          </div>
          <label style="margin-top:10px"><span>Яркость <output id="idle-val">20%</output></span><input id="idle-level" type="range" min="1" max="100" value="20"></label>
          <p class="hint">Касание или разговор с ассистентом возвращает обычную яркость.</p>
        </div>
      </div>
    </fieldset>
    <div class="row actions">
      <button id="timer-save" class="btn" disabled>Сохранить таймеры</button>
      <span id="timer-status" class="hint" role="status">Загрузка…</span>
      <button type="button" id="timer-retry" class="btn secondary" hidden>Повторить</button>
    </div>
  </form>
  <div class="card">
    <h2>Часы</h2>
    <div class="grid">
      <label>Часовой пояс
        <select id="tz">
          <option value="UTC">UTC</option>
          <option value="Europe/Kyiv">Europe/Kyiv (EET/EEST, летнее время)</option>
        </select>
      </label>
    </div>
    <p class="hint" id="tz-status">–</p>
    <p class="hint">Системное время хранится в UTC и синхронизируется по SNTP после подключения к Wi-Fi; пояс применяется к часам на экране и сохраняется в NVS. До установки времени часы на экране не отображаются.</p>
  </div>
  <div class="card">
    <h2>Wake word</h2>
    <p class="hint" id="ww-info">Загрузка…</p>
    <div id="ww-controls">
      <div class="row" style="margin-bottom:10px">
        <label style="flex-direction:row;align-items:center"><input id="ww-enabled" type="checkbox"> Включить распознавание</label>
      </div>
      <div class="grid">
        <label>Модель / фраза<select id="ww-model"></select></label>
        <label>Порог чувствительности <span id="ww-threshold-val">–</span><input id="ww-threshold" type="range" min="0.4" max="0.9999" step="0.0001"></label>
      </div>
      <div class="row" style="margin-top:12px">
        <button id="ww-save" class="btn">Сохранить</button>
        <button id="ww-test" class="btn secondary">Тест с микрофона (10 с)</button>
      </div>
      <p class="hint" id="ww-status"></p>
      <p class="hint" id="ww-test-status"></p>
      <p class="hint">Смена модели, порога или включения применяется после перезагрузки платы; выбор хранится в NVS. Тест работает в режиме ожидания и не запускает разговор.</p>
    </div>
  </div>
  <div class="card">
    <h2>Состояние</h2>
    <div class="grid">
      <div>
        <div class="kv"><span>Состояние</span><span id="st-state">–</span></div>
        <div class="kv"><span>Версия</span><span id="st-version">–</span></div>
        <div class="kv"><span>Плата</span><span id="st-board">–</span></div>
        <div class="kv"><span>IDF</span><span id="st-idf">–</span></div>
        <div class="kv"><span>Язык</span><span id="st-language">–</span></div>
        <div class="kv"><span>Перезапуск</span><span id="st-reset">–</span></div>
      </div>
      <div>
        <div class="kv"><span>Wi-Fi</span><span id="st-ssid">–</span></div>
        <div class="kv"><span>IP</span><span id="st-ip">–</span></div>
        <div class="kv"><span>RSSI</span><span id="st-rssi">–</span></div>
        <div class="kv"><span>MAC</span><span id="st-mac">–</span></div>
        <div class="kv"><span>RAM свободно</span><span id="st-heap">–</span></div>
        <div class="kv"><span>PSRAM свободно</span><span id="st-psram">–</span></div>
        <div class="kv"><span>NVS занято</span><span id="st-nvs">–</span></div>
      </div>
    </div>
  </div>
  <div class="card">
    <div class="row between">
      <div><h2 style="margin:0">Питание</h2><p class="hint">Перезагрузка прервёт текущий разговор.</p></div>
      <div class="row">
        <button id="reboot" class="btn danger">Перезагрузить</button>
        <button id="wifi-reset" class="btn secondary">Сменить Wi-Fi</button>
      </div>
    </div>
  </div>
  <p class="hint">Темы и переключатели модулей появятся в следующих этапах; управление агентом/голосом — в консоли xiaozhi.me.</p>
</section>

<section id="tab-ha" class="tab">
  <div class="card">
    <h2>Home Assistant</h2>
    <div class="grid">
      <label>URL сервера<input id="ha-url" type="url" placeholder="http://192.168.1.10:8123" autocomplete="off"></label>
      <label>Долгосрочный токен<input id="ha-token" type="password" placeholder="введите новый токен" autocomplete="new-password"></label>
    </div>
    <p class="hint">Проверка и загрузка используют сохранённые настройки. При смене адреса введите токен заново.</p>
    <p class="hint" id="ha-token-state">–</p>
    <div class="row" style="margin-top:12px">
      <button id="ha-save" class="btn">Сохранить</button>
      <button id="ha-clear" class="btn secondary">Удалить токен</button>
      <button id="ha-test" class="btn secondary">Проверить соединение</button>
    </div>
    <p class="hint" id="ha-result"></p>
  </div>
  <div class="card">
    <h2>Дашборд на экране платы · <span id="ha-count">–</span></h2>
    <div id="ha-tabs"></div>
    <div class="ha-editor">
      <div>
        <div id="ha-display">
          <div class="heading" id="ha-heading"></div>
          <div class="stats" id="ha-stats"></div>
          <div id="ha-pager"></div>
          <div id="ha-grid"></div>
        </div>
        <p class="hint">Перетащите плитку или потяните за правый нижний угол. Касание в редакторе выбирает плитку без отправки команды в HA.</p>
      </div>
      <div id="ha-edit"></div>
    </div>
    <details id="ha-energy" style="margin:16px 0">
      <summary>Энергия и Світло · источники HA</summary>
      <p class="hint">Ищите датчики по имени или ID. Для наличия сети выберите бинарный датчик, где on означает наличие питания.</p>
      <div class="row"><button id="power-fetch" class="btn secondary">Обновить список</button><span class="hint" id="power-result" role="status"></span></div>
      <div class="grid" style="margin-top:12px;grid-template-columns:repeat(auto-fit,minmax(min(100%,365px),1fr))" id="ha-power"></div>
      <label style="margin-top:14px">Світло · очередь почасовых отключений
        <select id="ha-queue" disabled><option value="">Не выбрана</option></select>
      </label>
      <p class="hint">График по очереди загружается напрямую из E-Svitlo Сумы. Установите часовой пояс Europe/Kyiv. Полоса «Факт» берётся из истории датчика сети HA.</p>
      <p class="hint">Изменения сохраняются вместе с дашбордом. Для АКБ минус означает зарядку, плюс — разряд. Если для автономности выбран заряд в %, время оценивается по текущей нагрузке до остатка 10%. Для резерва в А·ч выберите также напряжение АКБ.</p>
    </details>
    <div class="row between"><span class="hint" id="ha-bytes"></span><span class="hint">4 × 5 ячеек на панель</span></div>
    <div class="row" style="margin-top:12px">
      <button class="btn" id="ha-apply" disabled>Сохранить дашборд</button>
      <button class="btn secondary" id="ha-undo" disabled>Отменить изменения</button>
    </div>
  </div>
  <div class="card">
    <h2>Сущности Home Assistant</h2>
    <div class="row">
      <button id="ha-fetch" class="btn secondary">Загрузить из HA</button>
      <select id="ha-kind" aria-label="Тип сущности"><option value="">Все типы</option><option value="button">Кнопки</option><option value="sensor">Датчики</option><option value="toggle">Переключатели</option></select>
      <input type="search" style="flex:1;min-width:180px" id="ha-search" placeholder="Поиск по имени или entity_id">
    </div>
    <p class="hint">Каталог остаётся в браузере. Плата сохраняет только выбранные плитки, их расположение и подписи.</p>
    <p class="hint" id="ha-found" aria-live="polite">Сначала сохраните URL и токен.</p>
    <div id="ha-list"></div>
    <button hidden class="btn secondary" id="ha-more">Показать ещё</button>
  </div>
</section>

<section id="tab-radio" class="tab">
  <div class="card">
    <div class="row between" style="margin-bottom:10px">
      <h2 style="margin:0">Станции</h2>
      <div class="row">
        <button id="radio-export" class="btn secondary">Экспорт</button>
        <label class="btn secondary" style="flex-direction:row;cursor:pointer">Импорт<input id="radio-import-file" type="file" accept="application/json,.json" hidden></label>
      </div>
    </div>
    <div class="row between" style="margin-bottom:10px">
      <p class="hint" id="radio-playback" style="margin:0">Ничего не играет.</p>
      <button id="radio-stop" class="btn secondary">Остановить</button>
    </div>
    <div id="radio-list"><p class="hint">Загрузка…</p></div>
    <p class="hint" id="radio-status"></p>
  </div>
  <div class="card">
    <h2>Найти станции</h2>
    <div class="row">
      <label style="flex:1">Название или страна<input id="radio-search-input" maxlength="64" placeholder="например, радио рокс украина" autocomplete="off"></label>
      <button id="radio-search" class="btn secondary">Найти</button>
    </div>
    <div id="radio-search-results"></div>
    <p class="hint" id="radio-search-status"></p>
  </div>
  <div class="card">
    <h2 id="radio-form-title">Добавить станцию</h2>
    <div class="grid">
      <label>Название<input id="radio-name" maxlength="64" autocomplete="off"></label>
      <label>URL потока<input id="radio-url" type="url" maxlength="512" placeholder="https://example.com/stream.mp3" autocomplete="off"></label>
    </div>
    <div class="row" style="margin-top:10px">
      <label style="flex-direction:row;align-items:center"><input id="radio-favorite" type="checkbox"> В избранном</label>
      <button id="radio-save" class="btn">Сохранить</button>
      <button id="radio-cancel" class="btn secondary" hidden>Отмена</button>
      <button id="radio-check" class="btn secondary">Подобрать качество</button>
    </div>
    <p class="hint" id="radio-check-result"></p>
    <label>Качество потока<select id="radio-quality" disabled><option>Введите URL или найдите станцию</option></select></label>
    <p class="hint">До 128 кбит/с • MP3 и AAC+. При слабом Wi-Fi выберите 32 или 64 кбит/с. Для поиска других вариантов укажите название и нажмите «Подобрать качество».</p>
  </div>
</section>

<section id="tab-radar" class="tab">
  <div class="card">
    <h2>Район наблюдения</h2>
    <p class="hint">Карта показывает всю Украину. Сводка справа относится только к выбранному району.</p>
    <div class="grid">
      <label>Область<select id="radar-region" disabled></select></label>
      <label>Район<select id="radar-district" disabled></select></label>
    </div>
    <div class="row" style="margin-top:16px">
      <button class="btn" id="radar-save" disabled>Сохранить</button>
      <span class="hint" id="radar-result" role="status"></span>
    </div>
    <p class="hint">Красный и жёлтый обозначают уровень тревоги. Круглая отметка означает, что курс неизвестен.
    Время обновления показано в часовом поясе платы. Источник — <a href="https://neptun.in.ua/" target="_blank" rel="noopener" style="color:var(--accent)">NEPTUN</a>.</p>
  </div>
</section>
<section id="tab-weather" class="tab">
  <div class="card">
    <h2>Погода</h2>
    <div class="grid">
      <label>Источник
        <select id="weather-source">
          <option value="open-meteo">Open-Meteo</option>
          <option value="met-no">MET Norway</option>
          <option value="yandex">Яндекс.Погода</option>
        </select>
      </label>
      <label>Город по умолчанию<input id="weather-city" maxlength="64" autocomplete="off"></label>
      <label>Ключ API<input id="weather-key" type="password" placeholder="введите новый ключ" autocomplete="new-password"></label>
    </div>
    <p class="hint" id="weather-key-state">–</p>
    <div class="row" style="margin-top:12px">
      <button id="weather-save" class="btn">Сохранить</button>
      <button id="weather-clear" class="btn secondary">Удалить ключ</button>
      <button id="weather-refresh" class="btn secondary">Обновить прогноз</button>
    </div>
    <p class="hint" id="weather-status"></p>
    <h2 style="margin-top:16px">Поиск города</h2>
    <div class="row">
      <label style="flex:1">Название<input id="weather-search-input" maxlength="64" autocomplete="off" placeholder="например, Киев"></label>
      <button id="weather-search" class="btn secondary">Найти</button>
    </div>
    <div id="weather-cities"><p class="hint">Введите название города и нажмите «Найти».</p></div>
    <p class="hint" id="weather-search-status"></p>
    <p class="hint">Ключ не возвращается в API и не попадает в логи. Open-Meteo работает без ключа; MET Norway и Яндекс пока не поддерживаются. Выбор города сохраняется в NVS; разовый голосовой запрос о другом городе не меняет город по умолчанию.</p>
  </div>
</section>
</main>
<div id="toast"></div>
<script>
const $ = (id) => document.getElementById(id);
$('web-theme').value = webTheme;
$('web-theme').onchange = e => {
  webTheme = e.target.value;
  paintWeb();
  try { localStorage.setItem('web-theme', webTheme); } catch {}
};
const region=$('radar-region'), district=$('radar-district'), radarSave=$('radar-save'), radarResult=$('radar-result');
let areas=[], radarSaved='', radarBusy=false;
function radarChanged() {
  radarSave.disabled=radarBusy || (region.value && !district.value) || district.value===radarSaved;
  radarResult.textContent='';
}
function fillDistricts() {
  district.replaceChildren(new Option('Выберите район',''));
  const rows=areas.filter(([id,,parent])=>id!==parent && parent===region.value);
  if(region.value && !rows.length) rows.push(areas.find(([id])=>id===region.value));
  for(const [id,name] of rows) district.add(new Option(name,id));
  if(rows.length===1)district.value=rows[0][0];
  district.disabled=radarBusy || !region.value;
  radarChanged();
}
region.onchange=fillDistricts;
district.onchange=radarChanged;
async function loadRadar(){
  if(radarBusy || areas.length)return;
  radarBusy=true;
  radarResult.textContent='Загрузка…';
  try {
    const data=await api('GET','/api/v1/radar');
    areas=data.areas.sort((a,b)=>a[1].localeCompare(b[1],'uk'));
    radarSaved=data.district;
    region.replaceChildren(new Option('Без района',''));
    for(const [id,name,parent] of areas)if(id===parent) region.add(new Option(name,id));
    region.value=areas.find(([id])=>id===radarSaved)?.[2] || '';
    radarBusy=false;region.disabled=false;
    fillDistricts();
    district.value=radarSaved;
    radarChanged();
  }catch(e){radarResult.textContent=e.message;}
  finally{radarBusy=false;}
}
radarSave.onclick=async()=>{
  radarBusy=region.disabled=district.disabled=radarSave.disabled=true;
  let message;
  try{
    const data=await api('PUT','/api/v1/radar',{district:district.value});
    radarSaved=data.district;
    message='Сохранено на устройстве';
  }catch(e){message=e.message;}
  finally{
    radarBusy=region.disabled=false;district.disabled=!region.value;
    radarChanged();radarResult.textContent=message;
  }
};
let activeTab = 'device';
let toastTimer = null;

function showToast(message, isError) {
  const el = $('toast');
  el.textContent = message;
  el.className = 'show' + (isError ? ' err' : '');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { el.className = ''; }, 3500);
}

async function api(method, path, body) {
  const options = { method, credentials: 'same-origin', headers: { 'X-Panel-Request': '1' } };
  if (body !== undefined) {
    options.headers['Content-Type'] = 'application/json';
    options.body = JSON.stringify(body);
  }
  const response = await fetch(path, options);
  const text = await response.text();
  let data = null;
  try { data = text ? JSON.parse(text) : null; } catch (e) { data = { error: text }; }
  if (!response.ok) {
    throw new Error((data && data.error) ? data.error : ('HTTP ' + response.status));
  }
  return data;
}

function setConn(ok, text) {
  const el = $('conn');
  el.textContent = text;
  el.className = 'pill ' + (ok ? 'ok' : 'err');
}

function fmtBytes(value) {
  if (!Number.isFinite(value)) return '–';
  if (value >= 1048576) return (value / 1048576).toFixed(2) + ' МиБ';
  if (value >= 1024) return (value / 1024).toFixed(1) + ' КиБ';
  return value + ' Б';
}

const stateNames = {
  starting: 'запуск', wificonfiguring: 'настройка Wi-Fi', idle: 'ожидание',
  connecting: 'соединение', listening: 'слушаю', speaking: 'говорю',
  notifying: 'уведомление', upgrading: 'обновление', activating: 'активация',
  audiotesting: 'тест аудио', fatalerror: 'ошибка'
};

async function loadStatus() {
  try {
    const s = await api('GET', '/api/v1/status');
    setConn(true, 'на связи');
    $('device-title').textContent = 'ESP32-8048S050C — ' + (s.network && s.network.ip ? s.network.ip : 'панель');
    $('st-state').textContent = stateNames[s.state] || s.state || '–';
    $('st-version').textContent = (s.device.version || '–') + (s.device.idf ? ' / IDF ' + s.device.idf : '');
    $('st-board').textContent = s.device.board_name || s.device.board || '–';
    $('st-idf').textContent = s.device.idf || '–';
    $('st-language').textContent = s.device.language || '–';
    $('st-reset').textContent = s.device.reset_reason || '–';
    $('st-ssid').textContent = (s.network && s.network.ssid) || '–';
    $('st-ip').textContent = (s.network && s.network.ip) || '–';
    $('st-rssi').textContent = s.network && Number.isFinite(s.network.rssi) ? s.network.rssi + ' дБм' : '–';
    $('st-mac').textContent = s.device.mac || '–';
    $('st-heap').textContent = fmtBytes(s.memory.free_heap) + ' из ' + fmtBytes(s.memory.total_heap);
    $('st-psram').textContent = fmtBytes(s.memory.free_psram) + ' из ' + fmtBytes(s.memory.total_psram);
    $('st-nvs').textContent = s.memory.nvs_used + ' / ' + s.memory.nvs_total + ' записей';
    if (document.activeElement !== $('volume')) {
      $('volume').value = s.audio.volume;
      $('volume-val').textContent = s.audio.volume + '%';
    }
    if (document.activeElement !== $('brightness')) {
      $('brightness').value = s.screen.brightness;
      $('brightness-val').textContent = s.screen.brightness + '%';
    }
    $('ha-display').dataset.theme = s.screen.theme;
    if (document.activeElement !== $('theme')) {
      $('theme').value = s.screen.theme || 'light';
    }
    if (s.modules) {
      if (document.activeElement !== $('mod-radio')) $('mod-radio').checked = !!s.modules.radio;
      if (document.activeElement !== $('mod-weather')) $('mod-weather').checked = !!s.modules.weather;
      if (document.activeElement !== $('mod-ha')) $('mod-ha').checked = !!s.modules.home_assistant;
    }
    if (s.clock) {
      if (document.activeElement !== $('tz')) $('tz').value = s.clock.timezone || 'UTC';
      $('tz-status').textContent = s.clock.time_set
        ? 'Время установлено.'
        : 'Время ещё не установлено; часы появятся после синхронизации.';
    }
  } catch (e) {
    setConn(false, 'нет связи');
  }
}

const timerUrl='/api/v1/screen-timers';
const clockText=n=>String(Math.floor(n/60)).padStart(2,'0')+':'+String(n%60).padStart(2,'0');
let savedTimers;
function timerInputs() {
  for(const id of ['night-start','night-end']) $(id).disabled=!$('night-enabled').checked;
  for(const id of ['idle-delay','idle-unit','idle-level']) $(id).disabled=!$('idle-enabled').checked;
  $('idle-delay').max=$('idle-unit').value==='m'?1440:65535;
  $('idle-val').textContent=$('idle-level').value+'%';
  $('night-end').setCustomValidity($('night-start').value===$('night-end').value?'Укажите разное время начала и окончания':'');
}
function displayTimers(t){
  savedTimers=t;
  $('night-enabled').checked=t.dark_enabled;
  $('night-start').value=clockText(t.start);
  $('night-end').value=clockText(t.end);
  $('idle-enabled').checked=t.idle_enabled;
  $('idle-delay').value=t.delay;
  $('idle-unit').value=t.minutes?'m':'s';
  $('idle-level').value=t.brightness;
  timerInputs();
  $('timer-fields').disabled=false;
  $('timer-save').disabled=true;
}
async function loadTimers(){
  $('timer-retry').hidden=true;
  try{
    const t=await api('GET',timerUrl);
    if(!Number.isInteger(t.start))throw new Error('Настройки недоступны');
    displayTimers(t);
    $('timer-status').textContent='';
  }catch(e){$('timer-status').textContent=e.message;$('timer-retry').hidden=false;}
}
$('timer-retry').onclick=loadTimers;
$('timers').oninput=()=>{
  timerInputs();
  $('timer-save').disabled=false;
  $('timer-status').textContent='Есть несохранённые изменения';
};
$('timers').onsubmit=async event=>{
  event.preventDefault();
  const patch={dark_enabled:$('night-enabled').checked,start:$('night-start').valueAsNumber/60000,
    end:$('night-end').valueAsNumber/60000,idle_enabled:$('idle-enabled').checked,
    delay:$('idle-delay').valueAsNumber,minutes:$('idle-unit').value==='m',brightness:Number($('idle-level').value)};
  if(!patch.dark_enabled) Object.assign(patch,{start:savedTimers.start,end:savedTimers.end});
  if(!patch.idle_enabled) Object.assign(patch,{delay:savedTimers.delay,minutes:savedTimers.minutes,brightness:savedTimers.brightness});
  $('timer-fields').disabled=$('timer-save').disabled=true;
  try{
    displayTimers(await api('PUT',timerUrl,patch));
    $('timer-status').textContent='Сохранено на устройстве';
    setTimeout(loadStatus,1500);
  }catch(e){
    $('timer-fields').disabled=$('timer-save').disabled=false;
    $('timer-status').textContent=e.message;
  }
};

async function applySetting(patch) {
  try {
    const s = await api('PUT', '/api/v1/settings', patch);
    $('volume').value = s.audio.volume;
    $('volume-val').textContent = s.audio.volume + '%';
    $('brightness').value = s.screen.brightness;
    $('brightness-val').textContent = s.screen.brightness + '%';
    $('theme').value = s.screen.theme;
    $('ha-display').dataset.theme = s.screen.theme;
    if (s.clock) $('tz').value = s.clock.timezone || 'UTC';
    showToast('Сохранено');
  } catch (e) {
    showToast(e.message, true);
    loadStatus();
  }
}

async function applyModule(patch) {
  try {
    await api('PUT', '/api/v1/settings', patch);
    showToast('Сохранено');
    loadStatus();
  } catch (e) {
    showToast(e.message, true);
    loadStatus();
  }
}

$('mod-radio').addEventListener('change', () => applyModule({ radio_enabled: $('mod-radio').checked }));
$('mod-weather').addEventListener('change', () => applyModule({ weather_enabled: $('mod-weather').checked }));
$('mod-ha').addEventListener('change', () => applyModule({ ha_enabled: $('mod-ha').checked }));

$('volume').addEventListener('input', () => { $('volume-val').textContent = $('volume').value + '%'; });
$('brightness').addEventListener('input', () => { $('brightness-val').textContent = $('brightness').value + '%'; });
$('volume').addEventListener('change', () => applySetting({ volume: Number($('volume').value) }));
$('brightness').addEventListener('change', () => applySetting({ brightness: Number($('brightness').value) }));
$('theme').addEventListener('change', () => applySetting({ theme: $('theme').value }));
$('tz').addEventListener('change', () => applySetting({ timezone: $('tz').value }));
$('wifi-reset').addEventListener('click', async () => {
  if (!confirm('Забыть все сети Wi-Fi и перезагрузиться в режим точки доступа?')) return;
  try {
    await api('POST', '/api/v1/wifi/reset');
    showToast('Wi-Fi сброшен, перезагрузка…');
  } catch (e) {
    if (e instanceof TypeError) showToast('Перезагрузка…');
    else showToast(e.message, true);
  }
});

$('reboot').addEventListener('click', async () => {
  if (!confirm('Перезагрузить устройство?')) return;
  try {
    await api('POST', '/api/v1/reboot');
    showToast('Перезагрузка…');
  } catch (e) {
    // The board may restart before the HTTP response reaches the browser.
    if (e instanceof TypeError) showToast('Перезагрузка…');
    else showToast(e.message, true);
  }
});

let wakeWordModels = [];
let wakeWordTestTimer = null;

function wakeWordModelInfo(model) {
  return wakeWordModels.find(item => item.model === model) || null;
}

function updateWakeWordThresholdLabel() {
  const value = Number($('ww-threshold').value);
  $('ww-threshold-val').textContent = Number.isFinite(value) ? value.toFixed(2) : '–';
}

function renderWakeWord(w) {
  wakeWordModels = Array.isArray(w.available) ? w.available : [];
  const supported = !!w.supported;
  $('ww-controls').style.display = supported ? '' : 'none';
  $('ww-info').textContent = supported
    ? 'Модели берутся из assets текущей прошивки; можно выбрать любую из списка.'
    : 'Wake word не включён в эту сборку прошивки.';
  if (!supported) return;

  $('ww-enabled').checked = !!w.enabled;
  const select = $('ww-model');
  select.textContent = '';
  if (!wakeWordModels.length) {
    const option = document.createElement('option');
    option.value = '';
    option.textContent = 'нет доступных моделей';
    select.appendChild(option);
  }
  let selectedPresent = false;
  for (const item of wakeWordModels) {
    const option = document.createElement('option');
    option.value = item.model;
    option.textContent = (item.phrase || item.model) + ' — ' + item.model;
    if (item.model === w.model) selectedPresent = true;
    select.appendChild(option);
  }
  if (w.model && !selectedPresent) {
    const option = document.createElement('option');
    option.value = w.model;
    option.textContent = '(недоступна) ' + w.model;
    select.insertBefore(option, select.firstChild);
  }
  if (document.activeElement !== select) select.value = w.model || '';

  const slider = $('ww-threshold');
  if (document.activeElement !== slider) {
    const info = wakeWordModelInfo(w.model);
    const fallback = info && Number.isFinite(info.default_threshold) ? info.default_threshold : 0.63;
    slider.value = (w.threshold !== null && w.threshold !== undefined) ? w.threshold : fallback;
  }
  updateWakeWordThresholdLabel();

  let statusText = '';
  if (w.status === 'ready') {
    const hasThreshold = w.active_threshold !== null && w.active_threshold !== undefined;
    statusText = 'Работает: модель ' + (w.active_model || '–') +
      ', порог ' + (hasThreshold ? Number(w.active_threshold).toFixed(2) : 'по умолчанию') + '.';
    const info = wakeWordModelInfo(w.active_model);
    if (info && info.phrase) statusText += ' Фраза: «' + info.phrase + '».';
  } else if (w.status === 'pending') {
    statusText = 'Движок аудио ещё не инициализирован.';
  } else if (w.status === 'disabled') {
    statusText = 'Распознавание выключено; разговор запускается касанием экрана.';
  } else if (w.status === 'error') {
    statusText = 'Ошибка: ' + (w.error || 'wake word не загружен') +
      '. Разговор по-прежнему запускается касанием.';
  }
  if (w.restart_required) {
    statusText += (statusText ? ' ' : '') + 'Сохранённые изменения вступят в силу после перезагрузки платы.';
  }
  $('ww-status').textContent = statusText;

  const test = w.test || {};
  let testText = '';
  if (test.active) {
    const info = wakeWordModelInfo(w.active_model);
    const phrase = info && info.phrase ? ' «' + info.phrase + '»' : '';
    const seconds = Math.max(1, Math.ceil((test.expires_in_ms || 0) / 1000));
    testText = 'Слушаю… произнесите фразу' + phrase + ', осталось ' + seconds + ' с.';
  } else if (test.detected) {
    testText = 'Обнаружено: «' + (test.phrase || '') + '».';
  } else if (test.timed_out) {
    testText = 'Фраза не обнаружена за 10 с.';
  }
  $('ww-test-status').textContent = testText;
  $('ww-test').disabled = !!test.active;
}

function scheduleWakeWordTestPolling(testActive) {
  if (wakeWordTestTimer) {
    clearInterval(wakeWordTestTimer);
    wakeWordTestTimer = null;
  }
  if (!testActive) return;
  wakeWordTestTimer = setInterval(async () => {
    const w = await loadWakeWord();
    if (!w || !w.test || !w.test.active) {
      if (wakeWordTestTimer) {
        clearInterval(wakeWordTestTimer);
        wakeWordTestTimer = null;
      }
    }
  }, 1000);
}

async function loadWakeWord() {
  try {
    const w = await api('GET', '/api/v1/wake-word');
    renderWakeWord(w);
    if (w.test && w.test.active && !wakeWordTestTimer) scheduleWakeWordTestPolling(true);
    return w;
  } catch (e) {
    $('ww-info').textContent = 'Ошибка загрузки wake word: ' + e.message;
    return null;
  }
}

$('ww-model').addEventListener('change', () => {
  const info = wakeWordModelInfo($('ww-model').value);
  if (info && Number.isFinite(info.default_threshold)) {
    $('ww-threshold').value = info.default_threshold;
  }
  updateWakeWordThresholdLabel();
});
$('ww-threshold').addEventListener('input', updateWakeWordThresholdLabel);
$('ww-save').addEventListener('click', async () => {
  const btn = $('ww-save');
  btn.disabled = true;
  try {
    const model = $('ww-model').value;
    if (!model) throw new Error('модель wake word недоступна');
    const w = await api('PUT', '/api/v1/wake-word', {
      enabled: $('ww-enabled').checked,
      model,
      threshold: Number($('ww-threshold').value)
    });
    renderWakeWord(w);
    showToast(w.restart_required ? 'Сохранено; перезагрузите плату для применения' : 'Сохранено');
  } catch (e) {
    showToast(e.message, true);
  } finally {
    btn.disabled = false;
  }
});
$('ww-test').addEventListener('click', async () => {
  const btn = $('ww-test');
  btn.disabled = true;
  try {
    const w = await api('POST', '/api/v1/wake-word/test');
    renderWakeWord(w);
    scheduleWakeWordTestPolling(!!(w.test && w.test.active));
  } catch (e) {
    showToast(e.message, true);
    loadWakeWord();
  } finally {
    if (wakeWordTestTimer === null) btn.disabled = false;
  }
});

const haPath = '/api/v1/home-assistant';
let haCards = [], haSaved = null, haCatalog = new Map(), haLimit = 25;
let haLoading = false, haSaving = false, haGeneration = 0;

function haNode(parent, tag, cls, text) {
  const node = document.createElement(tag);
  node.className = cls;
  if (text !== undefined) node.textContent = text;
  parent.appendChild(node);
  return node;
}
function haButton(row, label, disabled, action) {
  const button = haNode(row, 'button', 'btn secondary', label);
  button.disabled = disabled || haSaving;
  button.onclick = action;
  return button;
}
let haPages = [], pageIndex = 0, selected = 0;
const haSnapshot = new Map();
const isButton = id => /^(button|input_button)\./.test(id);
let haPower = {};
const powerLabels = {
  grid:'Наличие сети',import:'Мощность сети · Вт',voltage:'Напряжение сети · В',
  outputVoltage:'Выходное напряжение инвертора · В',inverter:'Состояние инвертора',
  load:'Потребление дома · Вт',soc:'Заряд АКБ · %',battery:'Мощность АКБ · Вт',
  batteryVoltage:'Напряжение АКБ · В',temperature:'Температура АКБ · °C',
  runtime:'Автономность · время или заряд в %',today:'Расход дома за сегодня · кВт·ч',
  reserve:'Резерв АКБ · кВт·ч или А·ч'
};
const queueSelect=$('ha-queue');
for(let n=1;n<=6;n++)for(const part of [1,2]){
  const queue=n+'.'+part;
  queueSelect.add(new Option(queue,queue));
}
queueSelect.onchange=()=>{
  if(queueSelect.value)haPower.queue=queueSelect.value;
  else delete haPower.queue;
  haDirty();
};
function powerChoices(key,query) {
  const words=query.trim().toLowerCase().split(/\s+/);
  return [...haCatalog.values()].filter(([id,name])=>{
    if(!id.startsWith('binary_sensor.') && !(key!=='grid' && id.startsWith('sensor.')))return false;
    const label=(name+' '+id).toLowerCase();
    return words.every(word=>label.includes(word));
  });
}
function drawPower() {
  queueSelect.value=haPower.queue||'';
  queueSelect.disabled=haSaving || haSaved===null;
  const root=$('ha-power');
  root.replaceChildren();
  for(const [key,label] of Object.entries(powerLabels)){
    const field=haNode(root,'div','power-field');
    haNode(field,'span','hint',label);
    const picker=haNode(field,'details','ha-picker');
    picker.id='power-'+key;
    picker.setAttribute('name','power-picker');
    const summary=haNode(picker,'summary','');
    summary.setAttribute('aria-label',label);
    const value=haNode(summary,'span','');
    const note=haNode(field,'div','hint');
    const update=()=>{
      const id=haPower[key],row=haCatalog.get(id);
      value.textContent=row ? row[1]+' · '+row[2] : id?'Сохранено':haLoading?'Загрузка…':'Выберите датчик';
      note.textContent=id||'';
    };
    update();
    const menu=haNode(picker,'div','ha-menu');
    const search=haNode(menu,'input','');
    search.type='search';
    search.placeholder='Поиск по имени или entity_id';
    search.setAttribute('aria-label','Поиск · '+label);
    const options=haNode(menu,'div','ha-options');
    const choose=id=>{
      if(id)haPower[key]=id;else delete haPower[key];
      update();haDirty();picker.open=false;summary.focus({preventScroll:true});
    };
    const draw=()=>{
      options.replaceChildren();
      options.scrollTop=0;
      const matches=powerChoices(key,search.value);
      if(haPower[key] && !search.value)haButton(options,'Убрать привязку',false,()=>choose(''));
      if(!matches.length)haNode(options,'p','hint',haLoading?'Загрузка…':'Датчики не найдены');
      let index=0;
      function more(){
        const end=Math.min(index+50,matches.length);
        for(;index<end;index++){
          const [id,name,state]=matches[index];
          const btn=haButton(options,'',false,()=>choose(id));
          btn.dataset.id=id;
          btn.setAttribute('aria-pressed',String(haPower[key]===id));
          haNode(btn,'span','',name+' · '+state);
          haNode(btn,'small','',id);
        }
        if(index<matches.length){
          const next=haButton(options,'Показать ещё · '+(matches.length-index),false,()=>{next.remove();more();});
        }
      }
      more();
    };
    summary.onclick=e=>{if(haLoading||haSaving||haSaved===null)e.preventDefault();};
    picker.ontoggle=()=>{
      if(!picker.open){options.replaceChildren();return;}
      search.value='';draw();search.focus({preventScroll:true});
    };
    search.oninput=draw;
    search.onkeydown=e=>{
      if(e.key==='Enter'){e.preventDefault();options.querySelector('button[data-id]')?.click();}
    };
    picker.onkeydown=e=>{if(e.key==='Escape'){picker.open=false;summary.focus();}};
  }
}
$('ha-energy').ontoggle=()=>{
  if($('ha-energy').open && !haLoading && !haCatalog.size)$('ha-fetch').click();
};
$('power-fetch').onclick=()=>$('ha-fetch').click();
const serializeHa = () => JSON.stringify({pages:haPages,...(Object.keys(haPower).length?{energy:haPower}:{})});
function unpackHa(data) {
  if (!Array.isArray(data)) return data.pages;
  return [{title:'Дом', cards:data.map((c,i) => ({...c, box:data.length > 5 ?
    [i%4, Math.floor(i/4), 1, 1] : [0,i,4,1]}))}];
}
function haDirty() {
  const json = serializeHa(), bytes = new TextEncoder().encode(json).length;
  const disabled = haSaving || haSaved === null || haSaved === json;
  $('ha-undo').disabled = disabled;
  $('ha-apply').disabled = disabled || bytes > 3500 || haPages.some(p => !p.title.trim());
  $('ha-bytes').textContent = (haSaved !== json ? 'Есть изменения · ' : '') + bytes + ' / 3500 байт';
  $('ha-bytes').classList.toggle('over', bytes > 3500);
}
function freeBox([x,y,w,h], cards, except) {
  return x>=0 && y>=0 && w>0 && h>0 && x+w<=4 && y+h<=5 && cards.every(c => {
    const [a,b,u,v]=c.box;
    return c===except || x+w<=a || a+u<=x || y+h<=b || b+v<=y;
  });
}
function space(cards) {
  for (let y=0;y<5;y++) for(let x=0;x<4;x++) {
    if (freeBox([x,y,1,1],cards)) return [x,y,1,1];
  }
}
function newPanel() {
  if(haPages.length>=8) { showToast('Максимум 8 панелей',true); return false; }
  haPages.push({title:'Панель '+(haPages.length+1),cards:[]});
  pageIndex=haPages.length-1;
  selected=0;
  haCards=haPages[pageIndex].cards;
  return true;
}
function addHa(id) {
  if(!space(haCards) && !newPanel()) return;
  selected=haCards.length;
  haCards.push({id,name:'',box:space(haCards)});
  drawHaCards();
  showToast('Добавлено · '+haPages[pageIndex].title);
}
function placeTile(node,[x,y,w,h]) {
  Object.assign(node.style,{left:x*166/658*100+'%',top:y*66/322*100+'%',
    width:(w*166-6)/658*100+'%',height:(h*66-8)/322*100+'%'});
}
function changeBox(card,box) {
  if(freeBox(box,haCards,card)) card.box=box;
  else {
    const other=haCards.find(c=>c!==card && c.box.every((n,i)=>n===box[i]));
    if(other && card.box[2]===box[2] && card.box[3]===box[3]) {
      other.box=card.box; card.box=box;
    } else showToast('Нужно свободное место в пределах панели',true);
  }
  drawHaCards();
}
function dragHa(e,card,index,node) {
  if(haSaving || !e.isPrimary || e.button!==0) return;
  const resize=e.target.tagName==='I', r=$('ha-grid').getBoundingClientRect();
  const [x,y,w,h]=card.box;
  let next=card.box;
  node.setPointerCapture(e.pointerId);
  node.style.zIndex=3;
  node.onpointermove=ev=>{
    const dx=Math.round((ev.clientX-e.clientX)*658/r.width/166);
    const dy=Math.round((ev.clientY-e.clientY)*322/r.height/66);
    next=resize?[x,y,Math.max(1,Math.min(4-x,w+dx)),Math.max(1,Math.min(5-y,h+dy))]:
      [Math.max(0,Math.min(4-w,x+dx)),Math.max(0,Math.min(5-h,y+dy)),w,h];
    node.classList.toggle('invalid',!freeBox(next,haCards,card) &&
      !haCards.some(c=>c.box.every((n,i)=>n===next[i])));
    placeTile(node,next);
  };
  node.onpointerup=()=>{selected=index;changeBox(card,next);};
  node.onpointercancel=drawHaCards;
}
)PANELHTML"
#include "ha_icons.inc"
                          R"PANELHTML(
function drawIcon(parent,id) {
  if(!id)return;
  const icon=haNode(parent,'b','ha-symbol');
  icon.setAttribute('aria-hidden','true');
  const mask=haAtlas+' '+(id-1)*100/(haIcons.length-2)+'% center / '+(haIcons.length-1)*100+'% 100% no-repeat';
  icon.style.webkitMask=icon.style.mask=mask;
}
function iconPicker(edit,card){
  haNode(edit,'span','hint','Значок');
  const picker=haNode(edit,'details','ha-picker');
  const current=haNode(picker,'summary','');
  drawIcon(current,card.icon);
  current.append(haIcons[card.icon||0]);
  const menu=haNode(picker,'div','ha-menu');
  const search=haNode(menu,'input','');
  search.type='search';
  search.placeholder='Поиск значка';
  search.setAttribute('aria-label','Поиск значка');
  const options=haNode(menu,'div','ha-options');
  const render=()=>{
    options.replaceChildren();
    const q=search.value.toLowerCase().trim();
    for(const [id,title] of haIcons.entries()){
      if(!title.toLowerCase().includes(q))continue;
      const pick=haNode(options,'button','');
      pick.type='button';
      pick.disabled=haSaving;
      pick.setAttribute('aria-pressed',String(id===(card.icon||0)));
      drawIcon(pick,id);
      pick.append(title);
      pick.onclick=()=>{
        if(id)card.icon=id;else delete card.icon;
        drawHaCards();
        $('ha-edit').querySelector('summary')?.focus({preventScroll:true});
      };
    }
    if(!options.childElementCount)haNode(options,'span','hint','Ничего не найдено');
    options.scrollTop=0;
  };
  picker.ontoggle=()=>{if(picker.open){render();search.focus({preventScroll:true});}};
  search.oninput=render;
  picker.onkeydown=e=>{if(e.key==='Escape'){picker.open=false;current.focus();}};
}
function tileText(tile,card) {
  const data=haCatalog.get(card.id) || haSnapshot.get(card.id);
  const state=data?.[2] ?? '—';
  tile.children[0].textContent=card.name || data?.[1] || card.id;
  const press=isButton(card.id) && state!=='unavailable';
  tile.children[1].textContent=press?'Нажать':state;
  tile.children[1].style.color=press || ['on','home','playing'].includes(state)?'var(--ha-ink)':'';
}
function refreshValues() {
  document.querySelectorAll('#ha-grid .ha-tile').forEach((node,i)=>tileText(node,haCards[i]));
}
async function previewHa(refresh=false) {
  try {
    const version=haGeneration;
    let values=await api(refresh?'POST':'GET',haPath+'/preview');
    for(let i=0;refresh && i<4;i++) {
      await new Promise(resolve=>setTimeout(resolve,1200));
      if(version!==haGeneration) return;
      values=await api('GET',haPath+'/preview');
      if(values.length) break;
    }
    if(version!==haGeneration) return;
    for(const {id,name,state} of values){
      haSnapshot.set(id,[id,name,state]);
      if(haCatalog.has(id)) haCatalog.get(id)[2]=state;
    }
    refreshValues();
  } catch(e) { if(refresh) showToast(e.message,true); }
}
function showPanel(index) {
  pageIndex=index; selected=0; drawHaCards();
}
function drawHaCards() {
  if(!haPages.length) return;
  const panel=haPages[pageIndex], count=haPages.length;
  haCards=panel.cards;
  selected=Math.max(0,Math.min(selected,haCards.length-1));
  const card=haCards[selected];
  const tabs=$('ha-tabs'), grid=$('ha-grid'), edit=$('ha-edit'), pager=$('ha-pager');
  for(const box of [tabs,grid,edit,pager]) box.replaceChildren();
  $('ha-heading').textContent=panel.title;
  $('ha-count').textContent=haCards.length+' / 20';
  $('ha-stats').textContent=haCards.length?'Сущностей: '+haCards.length:'Добавьте карточки в веб-панели HA';
  haPages.forEach((page,i)=>{
    const tab=haButton(tabs,page.title,false,()=>showPanel(i));
    if(i===pageIndex) tab.className='btn';
  });
  haButton(tabs,'+ Панель',count>=8,()=>{if(newPanel()) drawHaCards();});
  if(count>1) {
    haButton(pager,'‹',false,()=>showPanel((pageIndex+count-1)%count));
    haNode(pager,'span','',(pageIndex+1)+'/'+count);
    haButton(pager,'›',false,()=>showPanel((pageIndex+1)%count));
  }
  haButton(pager,'↻',false,()=>previewHa(true)).title='Обновить значения активной панели платы';
  for(let y=0;y<5;y++) for(let x=0;x<4;x++) placeTile(haNode(grid,'div','cell'),[x,y,1,1]);
  haCards.forEach((c,i)=>{
    const [, ,w,h]=c.box;
    const tile=haNode(grid,'button','ha-tile'+(w===1||h>1?' stack':'')+(h>1?' big':'')+(i===selected?' chosen':''));
    tile.disabled=haSaving;
    placeTile(tile,c.box);
    haNode(tile,'span','');haNode(tile,'span','');
    tileText(tile,c);
    if(c.icon && haIcons[c.icon]) {tile.classList.add('with-icon');drawIcon(tile,c.icon);}
    if(i===selected) haNode(tile,'i','');
    tile.onpointerdown=e=>dragHa(e,c,i,tile);
    tile.onclick=e=>{if(!e.detail){selected=i;drawHaCards();}};
  });
  function field(label,value,max,onInput) {
    const input=haNode(haNode(edit,'label','',label),'input','');
    input.value=value; input.disabled=haSaving; input.maxLength=max;
    input.oninput=()=>{onInput(input.value);haDirty();};
    return input;
  }
  field('Название панели',panel.title,24,value=>{
    panel.title=value; $('ha-heading').textContent=value;tabs.children[pageIndex].textContent=value;
  });
  if(card) {
    const input=field('Подпись плитки',card.name,48,value=>{card.name=value;refreshValues();});
    input.placeholder=haCatalog.get(card.id)?.[1] || 'Имя из HA';
    const info=haNode(edit,'span','hint',card.id);
    info.style.overflowWrap='anywhere';
    iconPicker(edit,card);
    const size=haNode(edit,'div','row');
    for(const [pos,label,max] of [[2,'Ширина',4],[3,'Высота',5]]) {
      const select=haNode(haNode(size,'label','',label),'select','');
      for(let n=1;n<=max;n++) select.add(new Option(n,n));
      select.value=card.box[pos];select.disabled=haSaving;
      select.onchange=()=>{
        const box=card.box.slice();box[pos]=Number(select.value);
        box[0]=Math.min(box[0],4-box[2]);box[1]=Math.min(box[1],5-box[3]);
        changeBox(card,box);
      };
    }
    const move=haNode(edit,'div','row');
    for(const [label,dx,dy] of [['←',-1,0],['↑',0,-1],['↓',0,1],['→',1,0]]){
      const [x,y,w,h]=card.box;
      haButton(move,label,x+dx<0||y+dy<0||x+w+dx>4||y+h+dy>5,()=>changeBox(card,[x+dx,y+dy,w,h]));
    }
    if(count>1){
      const target=haNode(edit,'select','');
      target.disabled=haSaving;target.add(new Option('Перенести на…',''));
      haPages.forEach((p,i)=>{if(i!==pageIndex)target.add(new Option(p.title,i));});
      target.onchange=()=>{
        if(target.value==='') return;
        const dest=Number(target.value), list=haPages[dest].cards, box=space(list);
        if(!box || list.some(c=>c.id===card.id)){
          showToast('Нет места или сущность уже добавлена',true);target.value='';return;
        }
        haCards.splice(selected,1);card.box=box;selected=list.length;list.push(card);
        pageIndex=dest;drawHaCards();
      };
    }
    haButton(edit,'Удалить плитку',false,()=>{haCards.splice(selected,1);drawHaCards();});
  } else haNode(edit,'span','hint','Выберите сущности в каталоге ниже.');
  if(count>1) haButton(edit,'Удалить панель',false,()=>{
    if(panel.cards.length && !confirm('Удалить панель вместе с её плитками?'))return;
    haPages.splice(pageIndex,1);showPanel(Math.max(0,pageIndex-1));
  });
  haDirty();drawHaCatalog();
}
function drawHaCatalog() {
  const list = $('ha-list');
  list.replaceChildren();
  const query = $('ha-search').value.trim().toLowerCase();
  const kind=$('ha-kind').value;
  const match=id=>!kind || (kind==='button'?isButton(id):kind==='sensor'?/^(binary_)?sensor\./.test(id):/^(light|switch|fan|input_boolean)\./.test(id));
  const rows = [...haCatalog.values()].filter(([id, name]) => match(id) && (id + ' ' + name).toLowerCase().includes(query));
  if (haLoading || haCatalog.size) $('ha-found').textContent =
    (haLoading ? 'Загрузка… ' : '') + 'Найдено ' + rows.length + ' из ' + haCatalog.size;
  for (const [id, name, state] of rows.slice(0, haLimit)) {
    const row = haNode(list, 'div', 'station');
    const info = haNode(row, 'div', 'info');
    haNode(info, 'div', 'name', name + ' · ' + (isButton(id)?'Кнопка':state)).style.overflowWrap = 'anywhere';
    haNode(info, 'div', 'url', id);
    const added = haCards.some(c => c.id === id);
    haButton(row, added ? 'Добавлено' : 'Добавить', added || haSaved === null,
      () => addHa(id));
  }
  $('ha-more').hidden = rows.length <= haLimit;
}
function clearHaCatalog() {
  ++haGeneration;
  haCatalog.clear(); drawPower();
  $('power-result').textContent='';
  $('power-fetch').disabled=false;
  haLoading = $('ha-fetch').disabled = false;
  $('ha-found').textContent = 'Загрузите список с сохранёнными настройками.';
  drawHaCatalog();
}
$('ha-kind').onchange = $('ha-search').oninput = () => { haLimit = 25; drawHaCatalog(); };
$('ha-more').onclick = () => { haLimit += 25; drawHaCatalog(); };
$('ha-fetch').onclick = async () => {
  clearHaCatalog();
  const version = haGeneration;
  haLoading = $('ha-fetch').disabled = $('power-fetch').disabled = true;
  $('power-result').textContent='Загрузка датчиков…';
  drawPower();
  drawHaCatalog();
  try {
    let offset = 0;
    while (true) {
      const rows = await api('POST', haPath + '/entities', {offset});
      if (version !== haGeneration) return;
      for (const row of rows) haCatalog.set(row[0], row);
      offset += rows.length;
      refreshValues();
      drawHaCatalog();
      if (rows.length < 80) break;
    }
    $('power-result').textContent=offset?'Каталог загружен':'В HA нет сущностей';
    if (!offset) $('ha-found').textContent = 'В HA нет сущностей.';
  } catch (e) {
    if (version === haGeneration) { clearHaCatalog(); $('power-result').textContent = $('ha-found').textContent = e.message; }
  } finally {
    if (version === haGeneration) {
      haLoading = $('ha-fetch').disabled = false;
      $('power-fetch').disabled=false; drawPower(); drawHaCatalog();
    }
  }
};
$('ha-undo').onclick = () => { haPages = JSON.parse(haSaved).pages; haPower=JSON.parse(haSaved).energy||{}; drawPower(); showPanel(Math.min(pageIndex,haPages.length-1)); };
$('ha-apply').onclick = async () => {
  haSaving = true; drawPower();
  drawHaCards();
  try {
    const saved = await api('PUT', haPath + '/dashboard', JSON.parse(serializeHa()));
    haPages = saved.pages; haPower=saved.energy||{};
    haSaved = serializeHa();
    showToast('Дашборд сохранён на плате');
  } catch (e) { showToast(e.message, true); }
  finally { haSaving = false; drawPower(); drawHaCards(); }
};

async function loadHa() {
  try {
    const c = await api('GET', '/api/v1/home-assistant');
    if (haSaved === null) {
      const cards = await api('GET', haPath + '/dashboard');
      if (haSaved === null) {
        haPages = unpackHa(cards); haPower=cards.energy||{};
        haSaved = serializeHa();
        drawPower(); previewHa();
        drawHaCards();
      }
    }
    $('ha-url').value = c.url || '';
    $('ha-token').value = '';
    $('ha-token-state').textContent = c.has_token ? 'Токен сохранён на устройстве (не отображается).' : 'Токен не задан.';
  } catch (e) { showToast(e.message, true); }
}
$('ha-save').addEventListener('click', async () => {
  const body = { url: $('ha-url').value.trim() };
  const token = $('ha-token').value;
  if (token) body.token = token;
  try {
    await api('PUT', '/api/v1/home-assistant', body);
    $('ha-token').value = '';
    $('ha-result').textContent = '';
    showToast('Настройки Home Assistant сохранены');
    haSnapshot.clear();
    clearHaCatalog();
    refreshValues();
    loadHa();
  } catch (e) { showToast(e.message, true); }
});
$('ha-clear').addEventListener('click', async () => {
  if (!confirm('Удалить сохранённый токен Home Assistant?')) return;
  try {
    await api('PUT', '/api/v1/home-assistant', { token: '' });
    showToast('Токен удалён');
    haSnapshot.clear();
    clearHaCatalog();
    refreshValues();
    loadHa();
  } catch (e) { showToast(e.message, true); }
});
$('ha-test').addEventListener('click', async () => {
  const btn = $('ha-test');
  btn.disabled = true;
  $('ha-result').textContent = 'Проверка…';
  try {
    const r = await api('POST', '/api/v1/home-assistant/test');
    $('ha-result').textContent = r.ok ? ('Успешно: ' + r.message) : ('Ошибка: ' + r.message);
  } catch (e) {
    $('ha-result').textContent = 'Ошибка: ' + e.message;
  } finally { btn.disabled = false; }
});

let stations = [];
let editingId = null;
let playback = { state: 'stopped' };

const playbackNames = {
  stopped: 'Ничего не играет.',
  connecting: 'Подключение',
  playing: 'Играет',
  error: 'Ошибка'
};

function playbackActive() {
  return playback.state === 'playing' || playback.state === 'connecting';
}

function renderPlayback() {
  let text = playbackNames[playback.state] || 'Ничего не играет.';
  if (playbackActive()) {
    text += ': ' + (playback.name || playback.url || '–');
  } else if (playback.state === 'error' && playback.error) {
    text += ': ' + playback.error;
  }
  const el = $('radio-playback');
  if (el) el.textContent = text;
  const stop = $('radio-stop');
  if (stop) stop.disabled = !playbackActive();
  renderStations();
}

async function loadPlayback() {
  try {
    playback = await api('GET', '/api/v1/radio/playback');
    renderPlayback();
  } catch (e) {
    // The radio tab is not the only caller; errors are shown on actions.
  }
}

async function startStation(station) {
  try {
    playback = await api('POST', '/api/v1/radio/play', { id: station.id });
    renderPlayback();
    showToast('Включаю: ' + station.name);
  } catch (e) {
    showToast(e.message, true);
    loadPlayback();
  }
}

function renderStations() {
  const list = $('radio-list');
  list.textContent = '';
  if (!stations.length) {
    const p = document.createElement('p');
    p.className = 'hint';
    p.textContent = 'Станций пока нет.';
    list.appendChild(p);
    return;
  }
  for (const station of stations) {
    const row = document.createElement('div');
    row.className = 'station';
    const fav = document.createElement('input');
    fav.type = 'checkbox';
    fav.checked = !!station.favorite;
    fav.title = 'Избранное';
    fav.addEventListener('change', () => updateStation(station.id, { favorite: fav.checked }));
    const info = document.createElement('div');
    info.className = 'info';
    const name = document.createElement('div');
    name.className = 'name';
    name.textContent = station.name;
    const url = document.createElement('div');
    url.className = 'url';
    url.textContent = qualityLabel(station) + " · " + station.url;
    info.append(name, url);
    const edit = document.createElement('button');
    edit.className = 'btn secondary';
    edit.textContent = 'Изменить';
    edit.addEventListener('click', () => startEdit(station));
    const play = document.createElement('button');
    play.className = 'btn secondary';
    const isCurrent = playbackActive() && playback.station_id === station.id;
    play.textContent = isCurrent ? 'Играет' : 'Слушать';
    play.disabled = isCurrent;
    play.addEventListener('click', () => startStation(station));
    const del = document.createElement('button');
    del.className = 'btn danger';
    del.textContent = 'Удалить';
    del.addEventListener('click', () => deleteStation(station));
    row.append(fav, info, play, edit, del);
    list.appendChild(row);
  }
}

async function loadStations() {
  try {
    const data = await api('GET', '/api/v1/radio');
    stations = data.stations || [];
    renderStations();
  } catch (e) {
    $('radio-status').textContent = 'Ошибка загрузки: ' + e.message;
  }
}

function qualityLabel(s) {
  return s.bitrate ? s.bitrate + ' кбит/с · ' + s.codec : 'Качество не проверено';
}
function stationKey(name) {
  return name.toLowerCase().replace(/([ (–_-]+)(hd|[0-9]+ *(kbps|kbit|кбит\/с))\)?$/i, '').trim();
}
function fillQuality(select, variants, current) {
  select.textContent = '';
  for (const s of variants) {
    if (!(s.bitrate > 0 && s.bitrate <= 128) || !s.url) continue;
    const label = qualityLabel(s);
    const existing = Array.from(select.options).find(o => o.value === s.url || o.text === label);
    if (!existing) select.add(new Option(label, s.url));
    else if (s.url === current) existing.value = current;
  }
  if (!select.options.length) select.add(new Option('Нет проверенных потоков', ''));
  select.disabled = select.options.length < 2;
  if (Array.from(select.options).some(o => o.value === current)) select.value = current;
}
const quality = $('radio-quality');
let qualityRequest = 0;
function clearQuality() {
  ++qualityRequest;
  fillQuality(quality, [], '');
  $('radio-check-result').textContent = '';
}
quality.addEventListener('change', () => {
  $('radio-url').value = quality.value;
  $('radio-check-result').textContent = '';
});
$('radio-url').addEventListener('input', clearQuality);
$('radio-name').addEventListener('input', clearQuality);

function resetRadioForm() {
  clearQuality();
  editingId = null;
  $('radio-form-title').textContent = 'Добавить станцию';
  $('radio-name').value = '';
  $('radio-url').value = '';
  $('radio-favorite').checked = false;
  $('radio-cancel').hidden = true;
}

function startEdit(station) {
  clearQuality();
  editingId = station.id;
  fillQuality(quality, [station], station.url);
  $('radio-form-title').textContent = 'Изменить станцию';
  $('radio-name').value = station.name;
  $('radio-url').value = station.url;
  $('radio-favorite').checked = !!station.favorite;
  $('radio-cancel').hidden = false;
  $('radio-name').focus();
  if (isRoks(station.url)) findQuality();
}

$('radio-cancel').addEventListener('click', resetRadioForm);
$('radio-save').addEventListener('click', async () => {
  const body = {
    name: $('radio-name').value.trim(),
    url: $('radio-url').value.trim(),
    favorite: $('radio-favorite').checked
  };
  try {
    if (editingId) {
      body.id = editingId;
      await api('PUT', '/api/v1/radio/stations', body);
    } else {
      await api('POST', '/api/v1/radio/stations', body);
    }
    resetRadioForm();
    $('radio-status').textContent = '';
    showToast('Список станций сохранён');
    loadStations();
  } catch (e) { showToast(e.message, true); }
});
function isRoks(url) {
  return /^https?:\/\/online\.radioroks\.ua\/RadioROKS(_HD|_Live)?([?#]|$)/i.test(url);
}
async function findQuality() {
  const request = ++qualityRequest;
  const url = $('radio-url').value.trim();
  const name = $('radio-name').value.trim();
  const query = isRoks(url) ? 'Radio ROKS' : stationKey(name);
  const note = $('radio-check-result');
  note.textContent = 'Проверяю варианты…';
  const variants = [];
  let message = '';
  try {
    if (url && !isRoks(url)) {
      const check = await api('POST', '/api/v1/radio/check', { url });
      if (check.ok) variants.push({ ...check, url });
      else message = check.message;
    }
    if (request !== qualityRequest) return;
    if (query) {
      const data = await api('POST', '/api/v1/radio/search', { query, limit: 10 });
      variants.push(...data.stations.filter(s => stationKey(s.name) === stationKey(query)));
    }
  } catch (e) { message = message || e.message; }
  if (request !== qualityRequest) return;
  fillQuality(quality, variants, url);
  if (quality.value) {
    $('radio-url').value = quality.value;
    note.textContent = quality.value !== url ? 'Подобран другой поток. Проверьте адрес перед сохранением.' : '';
  } else note.textContent = message || 'Нет подходящих потоков. Уточните название или URL.';
}
$('radio-check').addEventListener('click', findQuality);
$('radio-url').addEventListener('change', () => {
  if (isRoks($('radio-url').value.trim())) findQuality();
});

async function updateStation(id, patch) {
  const station = stations.find(s => s.id === id);
  if (!station) return;
  try {
    await api('PUT', '/api/v1/radio/stations', Object.assign({ id, name: station.name, url: station.url, favorite: station.favorite }, patch));
    showToast('Сохранено');
    loadStations();
  } catch (e) { showToast(e.message, true); loadStations(); }
}

async function deleteStation(station) {
  if (!confirm('Удалить станцию «' + station.name + '»?')) return;
  try {
    await api('DELETE', '/api/v1/radio/stations?id=' + encodeURIComponent(station.id));
    showToast('Станция удалена');
    loadStations();
  } catch (e) { showToast(e.message, true); }
}

async function searchStations() {
  const query = $('radio-search-input').value.trim();
  const list = $('radio-search-results');
  if (!query) { showToast('Введите название станции', true); return; }
  $('radio-search-status').textContent = 'Поиск…';
  list.textContent = '';
  try {
    const data = await api('POST', '/api/v1/radio/search', { query, limit: 10 });
    const found = data.stations || [];
    $('radio-search-status').textContent = found.length
      ? 'Выберите станцию: «Слушать» запускает сразу, «Сохранить» добавляет в список.'
      : 'Ничего не найдено.';
    const groups = new Map();
    for (const s of found) {
      const key = stationKey(s.name);
      if (!groups.has(key)) groups.set(key, []);
      groups.get(key).push(s);
    }
    for (const variants of groups.values()) {
      let saved = variants.find(s => s.saved);
      let station = saved || variants[0];
      const select = document.createElement('select');
      select.setAttribute('aria-label', 'Качество ' + station.name);
      fillQuality(select, variants, station.url);
      const row = document.createElement('div');
      row.className = 'station';
      const info = document.createElement('div');
      info.className = 'info';
      const name = document.createElement('div');
      name.className = 'name';
      name.textContent = station.name;
      const detail = document.createElement('div');
      detail.className = 'url';
      detail.textContent = (station.detail ? station.detail + ' — ' : '') + station.url;
      info.append(name, detail);
      const play = document.createElement('button');
      play.className = 'btn secondary';
      play.textContent = 'Слушать';
      play.addEventListener('click', () => startStation(station));
      const save = document.createElement('button');
      save.className = 'btn secondary';
      save.textContent = station.saved ? 'Сохранена' : 'Сохранить';
      save.disabled = !!station.saved;
      save.addEventListener('click', async () => {
        save.disabled = true;
        select.disabled = true;
        try {
          const body = { name: station.name, url: station.url };
          if (saved) body.id = saved.id;
          const result = await api(saved ? 'PUT' : 'POST', '/api/v1/radio/stations', body);
          if (saved) {
            saved.saved = false;
          }
          saved = station;
          station.id = result.station.id;
          station.saved = true;
          save.textContent = 'Сохранена';
          $('radio-search-status').textContent = 'Качество сохранено.';
          if (body.id) await searchStations();
          loadStations();
        } catch (e) {
          showToast(e.message, true);
          save.disabled = false;
        } finally { select.disabled = select.options.length < 2; }
      });
      select.addEventListener('change', () => {
        station = variants.find(s => s.url === select.value);
        name.textContent = station.name;
        detail.textContent = (station.detail ? station.detail + ' — ' : '') + station.url;
        save.disabled = !!station.saved;
        save.textContent = station.saved ? 'Сохранена' : saved ? 'Сменить качество' : 'Сохранить';
      });
      row.append(info, select, play, save);
      list.appendChild(row);
    }
  } catch (e) {
    $('radio-search-status').textContent = 'Ошибка: ' + e.message;
  }
}

$('radio-search').addEventListener('click', searchStations);
$('radio-search-input').addEventListener('keydown', (event) => {
  if (event.key === 'Enter') searchStations();
});

$('radio-stop').addEventListener('click', async () => {
  try {
    playback = await api('POST', '/api/v1/radio/stop');
    renderPlayback();
    showToast('Радио остановлено');
  } catch (e) { showToast(e.message, true); }
});

$('radio-export').addEventListener('click', async () => {
  try {
    const data = await api('GET', '/api/v1/radio/export');
    const blob = new Blob([JSON.stringify(data, null, 2)], { type: 'application/json' });
    const link = document.createElement('a');
    link.href = URL.createObjectURL(blob);
    link.download = 'radio-stations.json';
    link.click();
    setTimeout(() => URL.revokeObjectURL(link.href), 1000);
  } catch (e) { showToast(e.message, true); }
});

$('radio-import-file').addEventListener('change', async (event) => {
  const file = event.target.files[0];
  if (!file) return;
  try {
    const parsed = JSON.parse(await file.text());
    const list = Array.isArray(parsed) ? parsed : parsed.stations;
    if (!Array.isArray(list)) throw new Error('Ожидается массив станций');
    if (!confirm('Заменить текущий список станций импортом (' + list.length + ')?')) return;
    await api('POST', '/api/v1/radio/import', { stations: list });
    showToast('Импорт выполнен');
    loadStations();
  } catch (e) {
    showToast('Ошибка импорта: ' + e.message, true);
  } finally {
    event.target.value = '';
  }
});

async function loadWeather() {
  try {
    const w = await api('GET', '/api/v1/weather');
    $('weather-source').value = w.source || 'open-meteo';
    $('weather-city').value = w.city || '';
    $('weather-key').value = '';
    $('weather-key-state').textContent = w.has_key ? 'Ключ сохранён на устройстве (не отображается).' : 'Ключ не задан.';
    let status = 'Источник: ' + w.source + ', город: ' + (w.city || 'не выбран');
    if (w.country) status += ' (' + w.country + ')';
    if (w.status) status += ', статус: ' + w.status;
    if (w.updated_at) status += ', обновлено: ' + new Date(w.updated_at * 1000).toLocaleString();
    const forecast = w.forecast || {};
    if (forecast.valid) {
      status += '. Сейчас ' + Math.round(forecast.temperature) + '°C' +
        (forecast.description ? ', ' + forecast.description : '') +
        ', от ' + Math.round(forecast.minimum) + '° до ' + Math.round(forecast.maximum) + '°';
    } else if (forecast.error) {
      status += '. Ошибка прогноза: ' + forecast.error;
    }
    $('weather-status').textContent = status;
  } catch (e) { showToast(e.message, true); }
}

async function searchCity() {
  const query = $('weather-search-input').value.trim();
  const list = $('weather-cities');
  if (!query) { showToast('Введите название города', true); return; }
  $('weather-search-status').textContent = 'Поиск…';
  list.textContent = '';
  try {
    const data = await api('POST', '/api/v1/weather/search', { query });
    const cities = data.cities || [];
    $('weather-search-status').textContent = cities.length ? 'Выберите город:' : 'Ничего не найдено.';
    for (const city of cities) {
      const row = document.createElement('div');
      row.className = 'row between';
      const label = document.createElement('span');
      label.textContent = city.label || city.name;
      const use = document.createElement('button');
      use.className = 'btn secondary';
      use.textContent = 'Сделать основным';
      use.addEventListener('click', async () => {
        use.disabled = true;
        try {
          await api('POST', '/api/v1/weather/city', { id: city.id });
          showToast('Город сохранён: ' + (city.label || city.name));
          $('weather-cities').textContent = '';
          $('weather-search-status').textContent = '';
          loadWeather();
        } catch (e) {
          showToast(e.message, true);
          use.disabled = false;
        }
      });
      row.append(label, use);
      list.appendChild(row);
    }
  } catch (e) {
    $('weather-search-status').textContent = 'Ошибка: ' + e.message;
  }
}

$('weather-search').addEventListener('click', searchCity);
$('weather-search-input').addEventListener('keydown', (event) => {
  if (event.key === 'Enter') searchCity();
});
$('weather-refresh').addEventListener('click', async () => {
  const btn = $('weather-refresh');
  btn.disabled = true;
  $('weather-status').textContent = 'Обновление…';
  try {
    await api('POST', '/api/v1/weather/refresh');
    loadWeather();
  } catch (e) {
    $('weather-status').textContent = 'Ошибка: ' + e.message;
  } finally { btn.disabled = false; }
});
$('weather-save').addEventListener('click', async () => {
  const body = { source: $('weather-source').value, city: $('weather-city').value.trim() };
  const key = $('weather-key').value;
  if (key) body.key = key;
  try {
    await api('PUT', '/api/v1/weather', body);
    $('weather-key').value = '';
    showToast('Настройки погоды сохранены');
    loadWeather();
  } catch (e) { showToast(e.message, true); }
});
$('weather-clear').addEventListener('click', async () => {
  if (!confirm('Удалить сохранённый ключ погоды?')) return;
  try {
    await api('PUT', '/api/v1/weather', { key: '' });
    showToast('Ключ удалён');
    loadWeather();
  } catch (e) { showToast(e.message, true); }
});

document.querySelectorAll('nav button').forEach((button) => {
  button.addEventListener('click', () => {
    activeTab = button.dataset.tab;
    document.querySelectorAll('nav button').forEach(b => b.classList.toggle('active', b === button));
    document.querySelectorAll('.tab').forEach(tab => tab.classList.toggle('active', tab.id === 'tab-' + activeTab));
    if (activeTab === 'device') { loadStatus(); loadWakeWord(); }
    if (activeTab === 'ha') { loadHa(); if (haSaved && haCards.length) previewHa(true); }
    if (activeTab === 'radio') { loadStations(); loadPlayback(); }
    if (activeTab === 'radar') loadRadar();
    if (activeTab === 'weather') loadWeather();
  });
});

loadStatus();
loadTimers();
loadWakeWord();
loadHa();
loadStations();
loadWeather();
setInterval(() => { if (activeTab === 'device' && !document.hidden) loadStatus(); }, 5000);
setInterval(() => { if (activeTab === 'radio' && !document.hidden) loadPlayback(); }, 3000);
</script>
</body>
</html>
)PANELHTML";

}  // namespace panel
