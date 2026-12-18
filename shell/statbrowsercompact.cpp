#include "shell/statbrowsercompact.h"
#include "shell/compactmode.h"

namespace fugue::shell {
namespace {
// "%ON%" is replaced. No raw-string delimiter clash: the script never contains )JS".
const char* kScript = R"JS((function () {
if (window.top !== window || window.__fugueCompactTabs) return;
var ON = %ON%, STAT = %STAT%, PCOL = %PCOL%, panelMode = false, panelTimer = null, showBtn = null, toggle = null, container = null, bar = null, label = null, overlay = null, observer = null, scheduled = false;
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
  if (c.classList && c.classList.contains('StatTabBackground')) {  // the tgui panel's strip: Buttons (wrap) or Tabs (scroll)
    var all = c.querySelectorAll('.Tabs__tab, .Button');
    for (var j = 0; j < all.length; j++) {
      if (!norm(all[j].textContent)) continue;
      var up = all[j].parentElement && all[j].parentElement.closest('.Tabs__tab');  // a Button inside a Tabs__tab is the same tab
      if (up && c.contains(up)) continue;
      out.push(all[j]);
    }
    return out;
  }
  if (hideEl && hideEl !== c && hideEl.contains(c) && c.children.length) {
    // The page wrapped its tabs in rows inside #menu: the list takes every tab of the same kind in all of them.
    var first = null;
    for (var f = 0; f < c.children.length && !first; f++) if (c.children[f].tagName !== 'SCRIPT' && c.children[f].tagName !== 'STYLE') first = c.children[f];
    if (first) {
      var sig = signature(first), every = hideEl.querySelectorAll(first.tagName);
      for (var m = 0; m < every.length; m++) if (signature(every[m]) === sig && tabLike(every[m])) out.push(every[m]);
      if (out.length) return out;
    }
  }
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
// Positive markers of the statbrowser: its #statcontent, or its #menu holding three or more .button tabs.
function panelEl() { return document.querySelector('.StatTabBackground'); }  // the tgui chat panel's stat tab strip (NSV, Bee)
function recognised() {
  if (panelEl()) return true;  // the one tgui page this script works with: its Stat strip is a CSS-only change (see installPanel)
  if (foreign()) return false;
  if (document.getElementById('statcontent')) return true;
  var m = document.getElementById('menu');
  return !!m && m.querySelectorAll('.button').length >= MINTABS;
}
// The tab container is looked for inside #menu only (the page's own strip may wrap its tabs in rows or a wrapper); #menu itself is
// what gets hidden. A page with a #statcontent and no #menu looks in the page's top-level blocks.
var hideEl = null;
function detect() {
  if (!recognised()) return null;
  var root = document.getElementById('menu'), cands;
  if (root) cands = [root].concat(Array.prototype.slice.call(root.querySelectorAll('div,ul,ol,nav,span,section')));
  else cands = Array.prototype.slice.call(document.querySelectorAll('div,ul,ol,nav,section,header'));
  var best = null, bestScore = 0;
  for (var i = 0; i < cands.length && i < 400; i++) {
    var s = score(cands[i]);
    if (s > bestScore) { best = cands[i]; bestScore = s; }  // the outermost on a tie
  }
  hideEl = best && root && root.contains(best) ? root : best;
  return best;
}
function buildBar() {
  var b = document.createElement('div');
  b.id = 'fugue-compact-tabs';
  b.style.cssText = 'position:static;z-index:2147483000;display:flex;box-sizing:border-box;padding:2px;gap:4px;background:#2f2f2f;';
  var btn = document.createElement('button');
  btn.type = 'button';
  btn.style.cssText = 'display:block;flex:1 1 auto;min-width:0;min-height:44px;box-sizing:border-box;margin:0;padding:6px 12px;text-align:left;font:inherit;font-size:16px;color:#eee;background:#3d3d3d;border:1px solid #777;border-radius:6px;';
  btn.addEventListener('click', function (e) { e.preventDefault(); openList(); });
  b.appendChild(btn);
  label = btn;
  labelTextNode = document.createTextNode('');
  labelText = null;
  btn.appendChild(labelTextNode);
  var ar = document.createElement('span');  // a drawn down triangle, built once: the glyph may be missing from a phone's fonts
  ar.style.cssText = 'display:inline-block;margin-left:10px;vertical-align:middle;border-left:6px solid transparent;border-right:6px solid transparent;border-top:8px solid currentColor;';
  btn.appendChild(ar);
  // Hide the status pane: the host collapses it and offers its own button to bring it back.
  var t = document.createElement('button');
  t.type = 'button';
  t.id = 'fugue-compact-status-toggle';
  t.setAttribute('aria-label', 'Hide status');
  t.title = 'Hide status';
  var up = document.createElement('span');  // a drawn up triangle
  up.style.cssText = 'display:inline-block;vertical-align:middle;border-left:7px solid transparent;border-right:7px solid transparent;border-bottom:9px solid currentColor;';
  t.appendChild(up);
  t.style.cssText = 'display:' + (STAT ? 'block' : 'none') + ';flex:0 0 44px;min-height:44px;box-sizing:border-box;margin:0;padding:0;font:inherit;font-size:16px;color:#eee;background:#3d3d3d;border:1px solid #777;border-radius:6px;';
  t.addEventListener('click', function (e) { e.preventDefault(); if (panelMode) setPanelCollapsed(true, true); else tell('toggle-status'); });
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
  if (!container || !label || !labelTextNode) return;
  var cur = current(), tabs = tabsOf(container);
  var text = cur ? norm(cur.textContent) : (tabs.length ? norm(tabs[0].textContent) : '');
  if (text === labelText) return;  // rewriting it would mutate the observed page for nothing
  labelText = text;
  labelTextNode.nodeValue = text;
}
function tell(op) { try { window.cef_to_byond('byond://__fugue_compact?op=' + op); } catch (x) {} }
// A one-time diagnostic for Logs -> Copy: class/id names only, never text.
function pathOf(el) {
  var out = [];
  for (var a = el; a && a.nodeType === 1 && a !== document.documentElement && out.length < 8; a = a.parentElement) {
    var s = a.tagName.toLowerCase();
    if (a.id) s += '#' + a.id;
    if (a.className && typeof a.className === 'string' && a.className.trim())
      s += '.' + a.className.trim().split(/\s+/).slice(0, 5).join('.');
    out.push(s);
  }
  return out.join('<');
}
function chromeVersion() {
  var m = navigator.userAgent.match(/Chrome\/([0-9.]+)/);
  return m ? m[1] : 'na';
}
// The latest layout state for Logs -> Copy (the host keeps the last line as a section). Classes only, never text.
function flushDiag() {
  diagTimer = null;
  if (pendingDiag === lastDiag) return;
  lastDiag = pendingDiag;
  ++diags;
  tell('diag ' + encodeURIComponent(lastDiag));
}
function sendDiag() {
  if (!container) return;
  var cs = getComputedStyle(container);
  var sec = container.querySelector('.Section');
  var rules = -1;
  try { rules = panelStyle && panelStyle.sheet ? panelStyle.sheet.cssRules.length : -1; } catch (x) { rules = -2; }  // -2: a CSP-blocked sheet
  pendingDiag =
    (panelMode ? 'panel ' : 'menu ') + pathOf(container) +
    ' disp=' + cs.display + ' h=' + Math.round(container.getBoundingClientRect().height) +
    ' sheet=' + (panelStyle && document.documentElement.contains(panelStyle) ? 1 : 0) + ' rules=' + rules +
    ' tab=' + (sec ? getComputedStyle(sec).display : '-') +
    ' stack=' + (markedStack ? 1 : 0) + ' col=' + (PCOL ? 1 : 0) +
    ' show=' + (showBtn && showBtn.style.display === 'block' ? 1 : 0) +
    ' ua=' + chromeVersion();
  if (pendingDiag === lastDiag) return;  // only a change is sent
  if (!lastDiag) { flushDiag(); return; }  // the first one goes out at once
  if (!diagTimer) diagTimer = setTimeout(flushDiag, 3000);  // then at most one per 3 s
}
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
  var h = hideEl || container;
  if (h && h.dataset && h.dataset.fugueTabsHidden) {
    h.style.display = h.dataset.fugueOldDisplay || '';
    delete h.dataset.fugueTabsHidden;
    delete h.dataset.fugueOldDisplay;
  }
  if (panelMode) {
    document.documentElement.classList.remove('fugue-compact-panel', 'fugue-stat-collapsed');
    unmarkStack();
    restoreForced();  // every property the strip and the marks were given goes back to what it had
    if (showBtn && showBtn.parentNode) showBtn.parentNode.removeChild(showBtn);
    showBtn = null;
    if (panelTimer) { clearInterval(panelTimer); panelTimer = null; }
    if (diagTimer) { clearTimeout(diagTimer); diagTimer = null; }
    window.removeEventListener('resize', syncBar);
    window.removeEventListener('scroll', syncBar, { capture: true });
    if (panelStyle && panelStyle.parentNode) panelStyle.parentNode.removeChild(panelStyle);
    panelStyle = null;
    panelMode = false;
  }
  if (bar && bar.parentNode) bar.parentNode.removeChild(bar);
  bar = null; label = null; labelTextNode = null; labelText = null; toggle = null; container = null; hideEl = null;
  if (observer) { observer.disconnect(); observer = null; }
}
)JS"
R"JS(// ---- The tgui chat panel (NSV, Bee): its Stat tabs and its chat are one React page. The strip keeps one row (46 px) and
// our opaque bar is drawn over that row from outside every React node; the tab rows are hidden with inline styles set
// through CSSOM, which a page's style-src CSP does not block, and the stylesheet is only a helper, re-created if removed.
// A pick clicks the page's own button. The stat part is collapsed the same way, and the page tells the host so it is
// remembered per server. Every property forced this way is recorded and restored when compact mode goes off.
var panelStyle = null, markedStack = null, markedDrag = null, markedChat = null;
var forced = [], labelTextNode = null, labelText = null, pendingDiag = '', lastDiag = '', diagTimer = null;
var applies = 0, diags = 0;
function ensureStyle() {
  if (panelStyle && panelStyle.parentNode && document.documentElement.contains(panelStyle)) return;
  panelStyle = document.createElement('style');
  panelStyle.id = 'fugue-compact-style';
  panelStyle.textContent =
    '.fugue-compact-panel .StatTabBackground{height:46px!important;min-height:46px!important;max-height:46px!important;overflow:hidden!important;padding:0!important;margin:0!important;border:0!important}' +
    '.fugue-compact-panel .StatTabBackground>*{display:none!important}' +  // no rows kept: the slot is the bar's one row
    '.fugue-stat-collapsed [data-fugue-stat="stack"],.fugue-stat-collapsed [data-fugue-stat="drag"]{display:none!important}' +
    '.fugue-stat-collapsed [data-fugue-stat="chat"]{height:100%!important}';
  (document.head || document.documentElement).appendChild(panelStyle);
}
// CSSOM writes: a style-src CSP blocks style elements and attributes from markup, not these. Each forced property keeps
// what it had, so uninstall() puts the page back exactly.
function force(el, prop, val) {
  if (!el) return;
  if (el.style.getPropertyValue(prop) === val && el.style.getPropertyPriority(prop) === 'important') return;
  var known = false;
  for (var i = 0; i < forced.length; i++) if (forced[i].el === el && forced[i].prop === prop) { known = true; break; }
  if (!known) forced.push({ el: el, prop: prop, val: el.style.getPropertyValue(prop), prio: el.style.getPropertyPriority(prop) });
  el.style.setProperty(prop, val, 'important');
}
function release(el, prop) {
  for (var i = forced.length - 1; i >= 0; i--) {
    var f = forced[i];
    if (f.el !== el || f.prop !== prop) continue;
    if (f.val) f.el.style.setProperty(f.prop, f.val, f.prio); else f.el.style.removeProperty(f.prop);
    forced.splice(i, 1);
    return;
  }
  // No record: the page's own inline style is left alone (React may have set it).
}
function restoreForced() {
  for (var i = forced.length - 1; i >= 0; i--) {
    var f = forced[i];
    if (f.val) f.el.style.setProperty(f.prop, f.val, f.prio); else f.el.style.removeProperty(f.prop);
  }
  forced = [];
}
function hideStripChildren(c) {
  for (var i = 0; i < c.children.length; i++) force(c.children[i], 'display', 'none');
}
function layoutStrip(c) {
  if (!c) return;
  force(c, 'height', '46px'); force(c, 'min-height', '46px'); force(c, 'max-height', '46px');
  force(c, 'overflow', 'hidden'); force(c, 'padding', '0'); force(c, 'margin', '0'); force(c, 'border', '0');
  hideStripChildren(c);
}
function markStack(c) {
  // The panel's layout: the stat Stack/Flex, then the drag handle (thin, holding the divider and its number input), then the
  // chat (its own tab strip). An inner Stack inside the stat panel is skipped: what follows it is not a handle.
  // Anything else: the layout is left alone (the strip is still folded, the stat part just cannot be hidden).
  unmarkStack();
  var stack = null, drag = null, chat = null;
  for (var a = c.parentElement; a && a !== document.body; a = a.parentElement) {
    if (!(a.classList.contains('Stack') || a.classList.contains('Flex'))) continue;
    var d = a.nextElementSibling, ch = d && d.nextElementSibling;
    if (!d || !ch) continue;
    if (d.getBoundingClientRect().height > 24 || !d.querySelector('.Divider, input')) continue;
    if (!ch.querySelector('[class*="Chat"], .Tabs')) continue;
    stack = a; drag = d; chat = ch; break;
  }
  if (!stack) return false;
  markedStack = stack; markedDrag = drag; markedChat = chat;
  stack.setAttribute('data-fugue-stat', 'stack');
  drag.setAttribute('data-fugue-stat', 'drag');
  chat.setAttribute('data-fugue-stat', 'chat');
  return true;
}
function unmarkStack() {
  var m = document.querySelectorAll('[data-fugue-stat]');
  for (var i = 0; i < m.length; i++) m[i].removeAttribute('data-fugue-stat');
  if (markedStack) release(markedStack, 'display');
  if (markedDrag) release(markedDrag, 'display');
  if (markedChat) release(markedChat, 'height');
  markedStack = markedDrag = markedChat = null;
}
function syncBar() {
  if (!panelMode || !bar) return;
  if (PCOL || !container) { bar.style.display = 'none'; return; }
  var r = container.getBoundingClientRect();
  if (r.width <= 0 || r.height <= 0) { bar.style.display = 'none'; return; }
  bar.style.display = 'flex';
  bar.style.left = r.left + 'px';
  bar.style.top = r.top + 'px';
  bar.style.width = r.width + 'px';
}
function applyCollapse() {
  if (!markedStack) return false;
  if (PCOL) {
    force(markedStack, 'display', 'none');
    force(markedDrag, 'display', 'none');
    force(markedChat, 'height', '100%');
  } else {
    release(markedStack, 'display');
    release(markedDrag, 'display');
    release(markedChat, 'height');
  }
  return true;
}
function setPanelCollapsed(on, tellHost) {
  PCOL = !!on;
  var ok = applyCollapse();
  if (PCOL && !ok) PCOL = false;  // nothing marked: nothing collapsed, so no restore button either
  document.documentElement.classList.toggle('fugue-stat-collapsed', PCOL);
  if (showBtn) showBtn.style.display = PCOL ? 'block' : 'none';
  if (tellHost) tell(PCOL ? 'panel-collapsed' : 'panel-shown');
  syncBar();
  sendDiag();
  return PCOL;
}
function installPanel() {
  var c = panelEl();
  if (!c || tabsOf(c).length < MINTABS) return false;
  container = c;
  panelMode = true;
  hideEl = null;
  ensureStyle();
  layoutStrip(c);
  var stackOk = markStack(c);
  document.documentElement.classList.add('fugue-compact-panel');
  bar = buildBar();
  bar.style.position = 'fixed';  // over the strip's one reserved row, outside every React node
  bar.style.zIndex = '2147482000';
  bar.style.left = '0';
  bar.style.top = '0';
  document.body.appendChild(bar);
  toggle.style.display = stackOk ? 'block' : 'none';
  showBtn = document.createElement('button');
  showBtn.type = 'button';
  showBtn.id = 'fugue-compact-stat-show';
  showBtn.textContent = 'Status';
  var dn = document.createElement('span');
  dn.style.cssText = 'display:inline-block;margin-right:8px;vertical-align:middle;border-left:6px solid transparent;border-right:6px solid transparent;border-top:8px solid currentColor;';
  showBtn.insertBefore(dn, showBtn.firstChild);
  showBtn.style.cssText = 'display:none;position:fixed;left:4px;top:4px;z-index:2147482000;min-height:44px;padding:0 14px;box-sizing:border-box;font:inherit;font-size:16px;color:#eee;background:#3d3d3d;border:1px solid #777;border-radius:6px;';
  showBtn.addEventListener('click', function (e) { e.preventDefault(); setPanelCollapsed(false, true); });
  document.body.appendChild(showBtn);
  refreshLabel();
  observer = new MutationObserver(onMutations);
  observer.observe(c, { childList: true, subtree: true, attributes: true, characterData: true });
  observeMarks();
  window.addEventListener('resize', syncBar);
  window.addEventListener('scroll', syncBar, { capture: true, passive: true });  // a scrolled strip moves
  panelTimer = setInterval(keepPanel, 1000);
  setPanelCollapsed(PCOL && stackOk, false);
  syncBar();
  sendDiag();
  return true;
}
// Our own bar and the styles we write are not page activity; anything else is.
function onMutations(records) {
  for (var i = 0; i < records.length; i++) {
    var t = records[i].target;
    if (bar && (t === bar || bar.contains(t))) continue;
    schedule();
    return;
  }
}
// A re-render that overwrites a marked element's style is corrected at once, not up to a second later.
function observeMarks() {
  if (!observer) return;
  var o = { attributes: true, attributeFilter: ['style'] };
  if (markedStack) observer.observe(markedStack, o);
  if (markedDrag) observer.observe(markedDrag, o);
  if (markedChat) observer.observe(markedChat, o);
}
// Every second and on every page mutation: the page may drop the style element, re-render the strip, or reset a style.
function keepPanel() {
  if (!panelMode || !container) return;
  var repaired = false;
  if (!panelStyle || !document.documentElement.contains(panelStyle)) { ensureStyle(); repaired = true; }
  layoutStrip(container);
  if (bar && bar.parentNode !== document.body) { document.body.appendChild(bar); repaired = true; }
  if (!markedStack || !document.documentElement.contains(markedStack)) {
    markStack(container);
    observeMarks();
    if (toggle) toggle.style.display = markedStack ? 'block' : 'none';
    repaired = true;
  }
  applyCollapse();
  if (PCOL && !markedStack) setPanelCollapsed(false, true);
  syncBar();
  if (repaired) sendDiag();
}
function apply() {
  ++applies;
  scheduled = false;
  if (!ON) { uninstall(); return; }
  if (container && (!document.documentElement.contains(container) || !bar || !document.documentElement.contains(bar))) uninstall();
  if (!container) { install(); return; }
  if (tabsOf(container).length < MINTABS) { uninstall(); return; }
  if (panelMode) keepPanel();
  refreshLabel();
}
function install() {
  if (panelEl()) return installPanel();
  var c = detect();
  if (!c) return false;
  container = c;
  var h = hideEl || c;
  h.dataset.fugueOldDisplay = h.style.display || '';
  h.dataset.fugueTabsHidden = '1';
  bar = buildBar();
  h.parentNode.insertBefore(bar, h);
  h.style.setProperty('display', 'none', 'important');
  refreshLabel();
  sendDiag();
  observer = new MutationObserver(function () { schedule(); });
  observer.observe(c, { childList: true, subtree: true, attributes: true, characterData: true });
  return true;
}

function schedule() { if (scheduled) return; scheduled = true; setTimeout(apply, 60); }
window.__fugueCompactTabs = function (on) { ON = !!on; schedule(); };
window.__fugueCompactClose = function () { return closeList(); };
window.__fugueCompactStatus = function (offered) { STAT = !!offered; if (toggle && !panelMode) toggle.style.display = STAT ? 'block' : 'none'; };
window.__fugueCompactTabsState = function () { return { on: ON, installed: !!container, label: label ? label.textContent : '', toggle: !!toggle && toggle.style.display !== 'none' }; };
window.__fugueCompactStats = function () { return { applies: applies, diags: diags }; };
// Tabs are often created after load: watch the document until a strip shows up, then the strip itself.
function start() {
  apply();
  var docObserver = new MutationObserver(function () { if (ON && (!container || !container.isConnected)) schedule(); });
  docObserver.observe(document.documentElement, { childList: true, subtree: true });
  setTimeout(apply, 500);
  // Last probe. A page that is still not a recognised statbrowser is not going to become one: stop watching it.
  setTimeout(function () {
    apply();
    // A tgui chat panel mounts its Stat strip only after the first stat payload (slow servers take many seconds): keep the
    // (debounced, cheap) observer on such a page; every other unrecognised page stops being watched.
    var tguiPanel = !!document.getElementById('react-root') && !!document.querySelector('[class*="Chat"], .Pane');
    if (!container && !recognised() && !tguiPanel) {
      docObserver.disconnect();
      try { console.log('[fugue-compact] page left alone: statcontent=' + !!document.getElementById('statcontent') + ' menu=' + !!document.getElementById('menu') + ' foreign=' + foreign()); } catch (x) {}
    }
  }, 1500);
}
if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', start); else start();
})();)JS";
}  // namespace

QString statTabsCompactScript(bool initiallyOn, bool statusOffered, bool pageStatCollapsed) {
    if (!compact::available()) return {};
    return QString::fromLatin1(kScript)
        .replace(QStringLiteral("%ON%"), initiallyOn ? QStringLiteral("true") : QStringLiteral("false"))
        .replace(QStringLiteral("%STAT%"), statusOffered ? QStringLiteral("true") : QStringLiteral("false"))
        .replace(QStringLiteral("%PCOL%"), pageStatCollapsed ? QStringLiteral("true") : QStringLiteral("false"));
}

}  // namespace fugue::shell
