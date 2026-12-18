#include "shell/statbrowsercompact.h"
#include "shell/compactmode.h"

namespace fugue::shell {
namespace {
// "%ON%" is replaced. No raw-string delimiter clash: the script never contains )JS".
const char* kScript = R"JS((function () {
if (window.top !== window || window.__fugueCompactTabs) return;
var ON = %ON%, STAT = %STAT%, toggle = null, container = null, bar = null, label = null, overlay = null, observer = null, scheduled = false;
var SHORT = 32, MINTABS = 3;
function norm(s) { return String(s == null ? '' : s).replace(/\s+/g, ' ').trim(); }
function shown(el) {
  if (!el || !el.getBoundingClientRect) return false;
  var cs = window.getComputedStyle(el);
  if (cs.display === 'none' || cs.visibility === 'hidden') return false;
  var r = el.getBoundingClientRect();
  return r.width > 0 && r.height > 0;
}
function cls(el) {
  var c = el.className;
  return (c && c.baseVal !== undefined ? c.baseVal : c) || '';
}
// A tab-like element: a short one-line label, with few descendants.
function tabLike(el) {
  if (el.id === 'fugue-compact-tabs' || el.id === 'fugue-compact-list') return false;
  var t = norm(el.textContent);
  if (t.length < 1 || t.length > SHORT) return false;
  if (el.querySelectorAll('*').length > 4) return false;
  if (el.querySelector('input,select,textarea,table,img')) return false;
  return true;
}
function signature(el) { return el.tagName + '|' + cls(el).replace(/\b(active|selected|current|checked|focus|hover)\b/gi, '').replace(/\s+/g, ' ').trim(); }
function isActive(el) {
  if (/\b(active|selected|current|checked)\b/i.test(cls(el))) return true;
  if (el.getAttribute && (el.getAttribute('aria-selected') === 'true' || el.getAttribute('aria-current') === 'page')) return true;
  var inner = el.querySelector && el.querySelector('.active,.selected,.current,[aria-selected="true"]');
  if (inner) return true;
  var kids = el.children;
  for (var i = 0; i < kids.length; i++) if (/\b(active|selected|current|checked)\b/i.test(cls(kids[i]))) return true;
  return false;
}
function tabsOf(c) {
  var out = [];
  for (var i = 0; i < c.children.length; i++) {
    var k = c.children[i];
    if (k.tagName === 'SCRIPT' || k.tagName === 'STYLE' || k.tagName === 'BR') continue;
    if (k.dataset && k.dataset.fugueTabsHidden) continue;
    out.push(k);
  }
  return out;
}
function score(c) {
  if (c === document.body || c === document.documentElement) return 0;
  var kids = tabsOf(c);
  if (kids.length < MINTABS) return 0;
  var like = kids.filter(tabLike);
  if (like.length < MINTABS || like.length < kids.length * 0.8) return 0;
  var counts = {}, best = 0;
  like.forEach(function (k) { var s = signature(k); counts[s] = (counts[s] || 0) + 1; if (counts[s] > best) best = counts[s]; });
  if (best < MINTABS || best < like.length * 0.7) return 0;
  var shownKids = like.filter(shown);
  if (shownKids.length < MINTABS && !container) return 0;
  var r = c.getBoundingClientRect();
  var limit = Math.max(120, window.innerHeight * 0.3);
  if (r.top > limit && c.id !== 'menu') return 0;  // a tab strip is at the top of the page
  var s = like.length;
  if (c.id === 'menu' || /tablist/i.test(c.getAttribute('role') || '')) s += 100;
  if (/\b(tabs?|menu|nav)\b/i.test(cls(c)) || /tabs?|menu|nav/i.test(c.id || '')) s += 20;
  return s;
}
// Only a recognised statbrowser page is ever touched. The tg / Bee statbrowser is a static page with
// <div id="menu"> (the tab strip: one div.button > a per tab) and <div id="statcontent">. tgui windows (#react-root),
// tgchat and any other page are skipped outright: there is no generic "list near the top" heuristic.
function foreign() {
  return !!(document.getElementById('react-root') || document.getElementById('chat') ||
    document.querySelector('.tgui, [class*="tgui-"], [class*="Chat"], #tgui-root, [data-tgui]'));
}
function recognised() {
  return !foreign() && !!document.getElementById('menu') && !!document.getElementById('statcontent');
}
function detect() {
  if (!recognised()) return null;
  var m = document.getElementById('menu');
  if (tabsOf(m).filter(function (k) { return k.matches('.button') || k.querySelector('.button, a'); }).length < MINTABS) return null;
  return score(m) > 0 ? m : null;
}
function buildBar() {
  var b = document.createElement('div');
  b.id = 'fugue-compact-tabs';
  b.style.cssText = 'position:sticky;top:0;z-index:2147483000;display:flex;box-sizing:border-box;padding:2px;gap:4px;';
  var btn = document.createElement('button');
  btn.type = 'button';
  btn.style.cssText = 'display:block;flex:1 1 auto;min-width:0;min-height:44px;box-sizing:border-box;margin:0;padding:6px 12px;text-align:left;font:inherit;font-size:16px;color:inherit;background:rgba(128,128,128,.28);border:1px solid rgba(128,128,128,.6);border-radius:6px;';
  btn.addEventListener('click', function (e) { e.preventDefault(); openList(); });
  b.appendChild(btn);
  label = btn;
  // Hide the status pane: the host collapses it and offers its own button to bring it back.
  var t = document.createElement('button');
  t.type = 'button';
  t.id = 'fugue-compact-status-toggle';
  t.setAttribute('aria-label', 'Hide status');
  t.title = 'Hide status';
  t.textContent = '\u25B4';
  t.style.cssText = 'display:' + (STAT ? 'block' : 'none') + ';flex:0 0 44px;min-height:44px;box-sizing:border-box;margin:0;padding:0;font:inherit;font-size:16px;color:inherit;background:rgba(128,128,128,.28);border:1px solid rgba(128,128,128,.6);border-radius:6px;';
  t.addEventListener('click', function (e) { e.preventDefault(); tell('toggle-status'); });
  b.appendChild(t);
  toggle = t;
  return b;
}
function current() {
  var tabs = tabsOf(container);
  for (var i = 0; i < tabs.length; i++) if (isActive(tabs[i])) return tabs[i];
  return null;
}
function refreshLabel() {
  if (!container || !label) return;
  var cur = current(), tabs = tabsOf(container);
  var text = cur ? norm(cur.textContent) : (tabs.length ? norm(tabs[0].textContent) : '');
  label.textContent = text + '  \u25BE';
}
function tell(op) { try { window.cef_to_byond('byond://__fugue_compact?op=' + op); } catch (x) {} }
function closeList() { var was = !!overlay; if (overlay && overlay.parentNode) overlay.parentNode.removeChild(overlay); overlay = null; if (was) tell('list-closed'); return was; }
// Escape closes the list; the host calls __fugueCompactClose() for the Android Back key when it can.
document.addEventListener('keydown', function (e) { if (overlay && (e.key === 'Escape' || e.key === 'Esc')) { e.preventDefault(); e.stopPropagation(); closeList(); } }, true);
function openList() {
  if (!container) return;
  closeList();
  var tabs = tabsOf(container), cur = current();
  overlay = document.createElement('div');
  overlay.id = 'fugue-compact-list';
  overlay.style.cssText = 'position:fixed;left:0;top:0;right:0;bottom:0;z-index:2147483647;background:rgba(0,0,0,.5);';
  var panel = document.createElement('div');
  panel.style.cssText = 'position:absolute;left:8px;right:8px;top:8px;max-height:calc(100% - 16px);overflow-y:auto;-webkit-overflow-scrolling:touch;background:#262626;color:#eee;border:1px solid #777;border-radius:8px;font-family:sans-serif;';
  tabs.forEach(function (tab) {
    var row = document.createElement('div');
    var active = tab === cur;
    row.textContent = norm(tab.textContent);
    row.style.cssText = 'box-sizing:border-box;min-height:48px;line-height:48px;padding:0 16px;font-size:17px;border-bottom:1px solid rgba(255,255,255,.12);' + (active ? 'background:#3b6ea5;font-weight:bold;' : '');
    row.addEventListener('click', function (e) {
      e.stopPropagation();
      closeList();
      tab.click();  // the page's own handler: its state stays the page's
      setTimeout(refreshLabel, 50);
    });
    panel.appendChild(row);
  });
  overlay.addEventListener('click', closeList);
  overlay.appendChild(panel);
  document.body.appendChild(overlay);
  tell('list-open');  // the host's Back key closes the list before anything else
  var curRow = panel.children[tabs.indexOf(cur)];
  if (curRow && curRow.scrollIntoView) curRow.scrollIntoView({ block: 'center' });
}
function uninstall() {
  closeList();
  if (container) {
    if (container.dataset.fugueTabsHidden) {
      container.style.display = container.dataset.fugueOldDisplay || '';
      delete container.dataset.fugueTabsHidden;
      delete container.dataset.fugueOldDisplay;
    }
  }
  if (bar && bar.parentNode) bar.parentNode.removeChild(bar);
  bar = null; label = null; toggle = null; container = null;
  if (observer) { observer.disconnect(); observer = null; }
}
function install() {
  var c = detect();
  if (!c) return false;
  container = c;
  c.dataset.fugueOldDisplay = c.style.display || '';
  c.dataset.fugueTabsHidden = '1';
  bar = buildBar();
  c.parentNode.insertBefore(bar, c);
  c.style.setProperty('display', 'none', 'important');
  refreshLabel();
  observer = new MutationObserver(function () { schedule(); });
  observer.observe(c, { childList: true, subtree: true, attributes: true, characterData: true });
  return true;
}
function apply() {
  scheduled = false;
  if (!ON) { uninstall(); return; }
  if (container && (!container.isConnected || !bar || !bar.isConnected)) uninstall();
  if (!container) { install(); return; }
  if (tabsOf(container).length < MINTABS) { uninstall(); return; }
  refreshLabel();
}
function schedule() { if (scheduled) return; scheduled = true; setTimeout(apply, 60); }
window.__fugueCompactTabs = function (on) { ON = !!on; schedule(); };
window.__fugueCompactClose = function () { return closeList(); };
window.__fugueCompactStatus = function (offered) { STAT = !!offered; if (toggle) toggle.style.display = STAT ? 'block' : 'none'; };
window.__fugueCompactTabsState = function () { return { on: ON, installed: !!container, label: label ? label.textContent : '', toggle: !!toggle && toggle.style.display !== 'none' }; };
// Tabs are often created after load: watch the document until a strip shows up, then the strip itself.
function start() {
  apply();
  var docObserver = new MutationObserver(function () { if (ON && (!container || !container.isConnected)) schedule(); });
  docObserver.observe(document.documentElement, { childList: true, subtree: true });
  setTimeout(apply, 500);
  // Last probe. A page that is still not a recognised statbrowser is not going to become one: stop watching it.
  setTimeout(function () { apply(); if (!container && !recognised()) docObserver.disconnect(); }, 1500);
}
if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', start); else start();
})();)JS";
}  // namespace

QString statTabsCompactScript(bool initiallyOn, bool statusOffered) {
    if (!compact::available()) return {};
    return QString::fromLatin1(kScript)
        .replace(QStringLiteral("%ON%"), initiallyOn ? QStringLiteral("true") : QStringLiteral("false"))
        .replace(QStringLiteral("%STAT%"), statusOffered ? QStringLiteral("true") : QStringLiteral("false"));
}

}  // namespace fugue::shell
