'use strict';

const $ = selector => document.querySelector(selector);
const $$ = selector => document.querySelectorAll(selector);
function element(tag, className, text) {
  const el = document.createElement(tag);
  if (className) el.className = className;
  if (text != null) el.textContent = text;
  return el;
}

const icons = {
  search: 'M19.5 19.5 15 15 M17 10.5a6.5 6.5 0 1 1-13 0 6.5 6.5 0 1 1 13 0',
  help: 'M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0 M9.4 9a2.7 2.7 0 1 1 4.3 2.4Q12 12.5 12 14 M12 17h.01',
  sun: 'M16 12a4 4 0 1 1-8 0 4 4 0 1 1 8 0 M12 2v2 M12 20v2 M2 12h2 M20 12h2 M5 5l1.5 1.5 M17.5 17.5 19 19 M5 19l1.5-1.5 M17.5 6.5 19 5',
  moon: 'M20.5 14A9 9 0 0 1 10 3.5 9 9 0 1 0 20.5 14Z',
  tree: 'M4 4h5v5H4z M14 7h6v5h-6z M14 16h6v5h-6z M6.5 9v7q0 2.5 2.5 2.5h5 M9 7l5 2',
  list: 'M4 6h.5M4 12h.5M4 18h.5M9 6h11M9 12h11M9 18h11',
  fold: 'M5 3h14M5 21h14M8 7l4 3 4-3M8 17l4-3 4 3',
  unfold: 'M5 3h14M5 21h14M8 10l4-3 4 3M8 14l4 3 4-3',
  package: 'M12 2 3.5 7v10L12 22l8.5-5V7L12 2Z M3.5 7l8.5 5 8.5-5 M12 12v10 M8 4.5l8.5 5',
  leaf: 'M5 5h14v14H5z M9 9h6v6H9z',
  copy: 'M9 9h11v12H9z M15 6V3H4v12h2',
  route: 'M8 5a2.5 2.5 0 1 1-5 0 2.5 2.5 0 1 1 5 0 M21 19a2.5 2.5 0 1 1-5 0 2.5 2.5 0 1 1 5 0 M8 5h9a3.5 3.5 0 1 1 0 7H7a3.5 3.5 0 1 0 0 7h9',
  shield: 'M12 2 4 5v6c0 5 3 8 8 11 5-3 8-6 8-11V5l-8-3Z M8.5 12l2.5 2.5 5-5',
  right: 'M9 6l6 6-6 6',
  down: 'M6 9l6 6 6-6',
  up: 'M6 15l6-6 6 6',
  close: 'M6 6l12 12 M6 18 18 6',
};
function icon(name) {
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  const path = document.createElementNS(ns, 'path');
  path.setAttribute('d', icons[name]);
  svg.setAttribute('viewBox', '0 0 24 24');
  svg.setAttribute('aria-hidden', 'true');
  svg.setAttribute('class', 'glyph glyph-' + name);
  svg.append(path);
  return svg;
}
for (const el of $$('[data-icon]')) el.append(icon(el.dataset.icon));

const {nodes, roots} = JSON.parse($('#graph').textContent);
const ids = nodes.map((node, id) => {
  node.parents = [];
  node.lower = node.name.toLowerCase();
  node.search = node.path.slice(node.path.lastIndexOf('/') + 1).toLowerCase();
  return id;
});
for (const id of ids) {
  for (const child of nodes[id].refs) nodes[child].parents.push(id);
}
const rootSet = new Set(roots);
const total = ids.reduce((sum, id) => sum + nodes[id].nar, 0);
const viewport = $('#viewport');
const search = $('input');
const dialog = $('dialog');
const narrow = matchMedia('(max-width: 850px)');
const rowHeight = parseInt(getComputedStyle(viewport).getPropertyValue('--row-height'), 10);
const expanded = new Set();
const sortKeys = ['closure', 'added', 'nar', 'name'];
let order = 'closure';
let descending = true;
let view = 'tree';
let query = '';
let selected = 0;
let rows = [];
let related = 'deps';
let lastRange;
let beforeSearch;
let toastTimer;

function size(bytes) {
  const units = ['B', 'KiB', 'MiB', 'GiB', 'TiB', 'PiB', 'EiB'];
  let i = 0;
  while (bytes >= 1024 && i < units.length - 1) { bytes /= 1024; ++i; }
  return Number(bytes.toFixed(2)) + ' ' + units[i];
}
function label(id) {
  const node = nodes[id];
  return node.name + (node.prefix ? ' · ' + node.prefix : '');
}
function notice(text) {
  const el = $('#toast');
  el.textContent = text;
  el.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { el.hidden = true; }, 2400);
}
function compare(a, b) {
  const left = nodes[a], right = nodes[b];
  const diff = order === 'name' ? 0 : left[order] - right[order];
  if (diff) return descending ? -diff : diff;
  const byName = left.lower.localeCompare(right.lower) || a - b;
  return order === 'name' && descending ? -byName : byName;
}

// Compute a shortest route from any root once. Parent indices avoid storing
// a separate full route for every path in large system closures.
const predecessor = new Int32Array(nodes.length).fill(-1);
const pending = [...rootSet];
for (const root of pending) predecessor[root] = root;
for (let i = 0; i < pending.length; i++) {
  const id = pending[i];
  for (const child of nodes[id].refs) {
    if (predecessor[child] !== -1) continue;
    predecessor[child] = id;
    pending.push(child);
  }
}
function shortest(id) {
  if (predecessor[id] < 0) return [];
  const route = [id];
  while (id !== predecessor[id]) {
    id = predecessor[id];
    route.push(id);
  }
  return route.reverse();
}

function flat() { return !!query || view === 'all'; }
function currentRoute() {
  if (flat()) return shortest(rows[selected].id);
  return rows[selected].key.split('/').map(Number);
}

// A shared dependency can be expanded independently under different parents.
// Only materialize children of open branches; never follow cycles.
function buildRows() {
  if (flat()) {
    const fullPath = query.includes('/');
    const results = ids.filter(id => (fullPath ? nodes[id].path.toLowerCase() : nodes[id].search).includes(query));
    results.sort(compare);
    return results.map(id => ({id, key: String(id), depth: 0}));
  }
  const visible = [];
  const stack = [];
  function push(children, parent) {
    const sorted = [...children].sort(compare);
    for (let i = sorted.length - 1; i >= 0; --i) {
      const id = sorted[i];
      const key = parent ? parent.key + '/' + id : String(id);
      stack.push({id, key, parent, depth: parent ? parent.depth + 1 : 0,
                  last: i === sorted.length - 1});
    }
  }
  push(rootSet, null);
  while (stack.length) {
    const row = stack.pop();
    visible.push(row);
    if (!nodes[row.id].refs.length) continue;
    for (let p = row.parent; p; p = p.parent) {
      if (p.id === row.id) { row.cycle = true; break; }
    }
    if (row.cycle) continue;
    row.open = expanded.has(row.key);
    if (row.open) push(nodes[row.id].refs, row);
  }
  return visible;
}

function valueCell(node, key) {
  const cell = element('span', 'value ' + key);
  cell.title = node[key].toLocaleString() + ' bytes';
  if (key === 'closure') {
    const bar = element('span', 'track');
    const fill = element('span');
    fill.style.width = 100 * node.closure / (total || 1) + '%';
    bar.append(fill);
    cell.append(bar);
  }
  cell.append(size(node[key]));
  return cell;
}

function rowElement(row, index) {
  const node = nodes[row.id];
  const el = element('div', 'row grid');
  el.id = 'row-' + index;
  el.dataset.index = index;
  el.style.top = index * rowHeight + 'px';
  el.setAttribute('role', 'treeitem');
  el.setAttribute('aria-level', row.depth + 1);
  el.setAttribute('aria-selected', selected === index);
  el.setAttribute('aria-label', label(row.id) + ', closure ' + size(node.closure));
  const name = element('div', 'package-name');
  name.title = node.path;
  if (!flat()) {
    // Draw only the nearest guides so deep routes leave space for the name.
    const max = Math.min(9, Math.max(2, Math.floor(viewport.clientWidth / 120)));
    const chain = [];
    for (let p = row; p.parent && chain.length < max; p = p.parent) {
      chain.unshift(p);
    }
    if (row.depth > max) name.append(element('span', 'depth', '…'));
    for (const p of chain) {
      const guide = element('span', 'guide');
      if (!p.last) guide.classList.add('through');
      if (p === row) guide.classList.add('fork');
      name.append(guide);
    }
    if (row.open != null) {
      const toggle = element('button', 'toggle');
      toggle.tabIndex = -1;
      toggle.title = (row.open ? 'Collapse ' : 'Expand ') + label(row.id);
      toggle.setAttribute('aria-label', toggle.title);
      el.setAttribute('aria-expanded', row.open);
      toggle.append(icon(row.open ? 'down' : 'right'));
      name.append(toggle);
    } else {
      name.append(element('span', 'spacer'));
    }
  }
  name.append(icon(node.refs.length ? 'package' : 'leaf'));
  const text = element('span', 'label');
  const at = query ? node.lower.indexOf(query) : -1;
  if (at >= 0) {
    text.append(node.name.slice(0, at), element('mark', '', node.name.slice(at, at+query.length)),
                node.name.slice(at+query.length));
  } else {
    text.textContent = node.name;
  }
  name.append(text);
  if (node.prefix) name.append(element('span', 'prefix', node.prefix));
  if (row.cycle) name.append(element('span', 'prefix', 'cycle'));
  el.append(name, valueCell(node, 'closure'), valueCell(node, 'added'), valueCell(node, 'nar'));
  return el;
}

// Keep the DOM proportional to the viewport even when browsing all paths.
function paint(force = false) {
  const first = Math.max(0, Math.floor(viewport.scrollTop / rowHeight) - 5);
  const end = Math.min(rows.length, first + Math.ceil(viewport.clientHeight / rowHeight) + 11);
  if (!force && lastRange === first + ':' + end) return;
  lastRange = first + ':' + end;
  const content = document.createDocumentFragment();
  for (let i = first; i < end; i++) content.append(rowElement(rows[i], i));
  $('#rows').replaceChildren(content);
  if (selected >= first && selected < end)
    viewport.setAttribute('aria-activedescendant', 'row-' + selected);
  else viewport.removeAttribute('aria-activedescendant');
}

function scrollToSelection() {
  const top = selected * rowHeight;
  if (top < viewport.scrollTop) viewport.scrollTop = top;
  else if (top + rowHeight > viewport.scrollTop + viewport.clientHeight)
    viewport.scrollTop = top + rowHeight - viewport.clientHeight;
}

function rebuild(key) {
  rows = buildRows();
  selected = Math.max(0, rows.findIndex(row => row.key === key));
  $('#rows').style.height = rows.length * rowHeight + 'px';
  $('#empty').hidden = !!rows.length;
  $('#tree').setAttribute('aria-pressed', !flat());
  $('#all').setAttribute('aria-pressed', flat());
  $('#matches').textContent = query ? rows.length + (rows.length === 1 ? ' match' : ' matches') : '';
  $('#fold').hidden = flat() || !roots.some(id => nodes[id].refs.length);
  const isOpen = rows.some(row => row.open);
  const fold = isOpen ? 'Collapse all' : 'Expand roots';
  $('#fold').replaceChildren(icon(isOpen ? 'fold' : 'unfold'), fold);
  $('#fold').title = fold;
  $('.browser').dataset.order = order;
  $('#sort').value = order;
  for (const button of $$('[data-sort]')) {
    const active = button.dataset.sort === order;
    button.classList.toggle('active', active);
    button.querySelector('svg')?.remove();
    if (active) button.append(icon(descending ? 'down' : 'up'));
    const ascending = active ? descending : button.dataset.sort === 'name';
    button.title = 'Sort by ' + button.textContent.toLowerCase() +
        (ascending ? ' ascending' : ' descending');
  }
  $('#visible').textContent = rows.length.toLocaleString() + (flat() ? ' path' : ' row') +
      (rows.length === 1 ? '' : 's');
  scrollToSelection();
  paint(true);
  inspect();
}

function select(index, show = false) {
  if (!rows.length) return;
  const previous = selected;
  selected = Math.max(0, Math.min(rows.length - 1, index));
  scrollToSelection();
  paint();
  if (previous !== selected) {
    $('#row-' + previous)?.setAttribute('aria-selected', 'false');
    $('#row-' + selected)?.setAttribute('aria-selected', 'true');
    viewport.setAttribute('aria-activedescendant', 'row-' + selected);
    inspect();
  }
  if (show && narrow.matches) showDetails(true);
}

function reveal(route) {
  if (!route.length) return;
  query = search.value = '';
  view = 'tree';
  let key = String(route[0]);
  for (const id of route.slice(1)) {
    expanded.add(key);
    key += '/' + id;
  }
  rebuild(key);
  showDetails(false);
  viewport.focus({preventScroll:true});
}

function toggle(row) {
  if (row.open == null) return;
  if (row.open) expanded.delete(row.key);
  else expanded.add(row.key);
  rebuild(row.key);
}

function showDetails(open) {
  const drawer = narrow.matches && open;
  $('#details').classList.toggle('open', drawer);
  $('#shade').hidden = !drawer;
  $('.browser').inert = drawer;
  $('.topbar').inert = drawer;
  $('#details').setAttribute('role', drawer ? 'dialog' : 'complementary');
  $('#details').setAttribute('aria-modal', drawer);
  if (drawer) $('#close').focus({preventScroll:true});
}

function inspect() {
  const details = $('#details');
  details.classList.toggle('inactive', !rows.length);
  details.inert = !rows.length;
  if (!rows.length) return;
  const {id} = rows[selected];
  const node = nodes[id];
  $('#reveal').hidden = !flat();
  $('#name').textContent = label(id);
  $('#path').textContent = node.path;
  $('#sizes').replaceChildren();
  for (const [metric, title, help] of [
    ['closure', 'Closure', 'This path and all of its transitive dependencies'],
    ['added', 'Added', 'Bytes that disappear when this path is removed from the graph'],
    ['nar', 'NAR', 'Size of this path alone'],
  ]) {
    const stat = element('div', 'stat ' + metric);
    stat.title = help + ' (' + node[metric].toLocaleString() + ' bytes)';
    const track = element('span', 'track');
    const fill = element('span');
    fill.style.width = 100 * node[metric] / (node.closure || 1) + '%';
    track.append(fill);
    stat.append(element('span', '', title), track, element('strong', '', size(node[metric])));
    $('#sizes').append(stat);
  }
  $('#keys').textContent = node.keys.length ? node.keys.join(', ') : 'No signatures';
  $('.keys').title = node.keys.length ? 'Signature keys' : 'No signatures';
  $('#deps span').textContent = node.refs.length;
  $('#parents span').textContent = node.parents.length;
  showLinks();
  details.scrollTop = 0;
}

function showLinks() {
  if (!rows.length) return;
  const {id} = rows[selected];
  const node = nodes[id];
  const deps = related === 'deps';
  $('#deps').setAttribute('aria-pressed', deps);
  $('#parents').setAttribute('aria-pressed', !deps);
  const list = $('#links');
  list.replaceChildren();
  const links = [...(deps ? node.refs : node.parents)].sort(compare);
  if (!links.length) {
    list.append(element('p','muted',deps ? 'No direct dependencies.' : 'No paths depend on this root.'));
    return;
  }
  let shown = 0;
  function more() {
    const end = Math.min(shown + 80, links.length);
    for (; shown < end; shown++) {
      const other = links[shown];
      const button = element('button', 'related');
      button.append(icon(nodes[other].refs.length ? 'package' : 'leaf'),
                    element('span', '', label(other)), icon('right'));
      button.title = nodes[other].path;
      button.onclick = () => {
        const route = currentRoute();
        if (deps && !route.includes(other)) reveal([...route, other]);
        else if (!deps && route.at(-2) === other) reveal(route.slice(0, -1));
        else reveal(shortest(other));
      };
      list.append(button);
    }
    if (shown < links.length) {
      const next = element('button','more','Show more (' + (links.length - shown) + ')');
      next.onclick = () => { next.remove(); more(); };
      list.append(next);
    }
  }
  more();
}

function openDialog(title) {
  $('#title').textContent = title;
  $('#content').replaceChildren();
  dialog.showModal();
  return $('#content');
}

// Always include the current and shortest routes. Bound the additional
// reverse traversal because a DAG can contain exponentially many routes.
function routesTo(id) {
  const unique = new Map();
  function add(route) {
    if (route.length) unique.set(route.join('/'), route);
  }
  add(shortest(id));
  add(currentRoute());
  const stack = [{id, next:0}];
  const active = new Set([id]);
  let budget = 25000;
  while (stack.length && unique.size < 50 && --budget > 0) {
    const frame = stack.at(-1);
    if (frame.next === 0 && rootSet.has(frame.id))
      add(stack.map(item => item.id).reverse());
    const parents = nodes[frame.id].parents;
    if (frame.next >= parents.length) {
      active.delete(frame.id);
      stack.pop();
    } else {
      const parent = parents[frame.next++];
      if (active.has(parent)) continue;
      active.add(parent);
      stack.push({id:parent, next:0});
    }
  }
  return {routes:[...unique.values()].sort((a,b) => a.length - b.length),
          limited:stack.length > 0};
}

function showRoutes() {
  if (!rows.length) return;
  const {id} = rows[selected];
  const {routes, limited} = routesTo(id);
  const content = openDialog('Dependency routes');
  const summary = limited ? 'Showing ' + routes.length + ' routes' :
                  routes.length + (routes.length === 1 ? ' route' : ' routes');
  content.append(element('p', 'muted', summary + ' to ' + label(id) + '. Select a route to follow it in the tree.'));
  const here = currentRoute().join('/');
  routes.forEach((route, index) => {
    const button = element('button', 'route-choice');
    const hops = route.length - 1;
    let title = hops === 0 ? 'Root path' : hops + (hops === 1 ? ' step' : ' steps');
    if (!index && hops) title += '  ·  shortest';
    if (route.join('/') === here) title += '  ·  current';
    button.append(element('strong','',title));
    const chain = element('span', 'chain');
    route.forEach((part, i) => {
      if (i) chain.append(icon('right'));
      chain.append(element('span', '', label(part)));
    });
    button.append(chain);
    button.onclick = () => { dialog.close(); reveal(route); };
    content.append(button);
  });
}

function help() {
  const content = openDialog('Using nix-tree');
  for (const [title, description] of [
    ['Tree', 'Expand a package with its arrow. Shared paths can appear in several branches.'],
    ['All paths', 'Compare each path once. Search includes the store hash. Enter reveals a shortest route in the tree.'],
    ['Closure', 'This path and all its dependencies, counting each path once. Tree bars compare closures with the total snapshot.'],
    ['Added', 'Bytes no longer reachable from any root when this path is removed.'],
    ['NAR', 'The size of the path itself. Detail bars compare each size with the selected closure.'],
    ['↑ ↓  or  J K', 'Move the selection. Home, End and Page Up/Down also work.'],
    ['← →  or  H L', 'Collapse, expand or move between parent and child.'],
    ['Enter', 'Expand a branch or reveal a search result.'],
    ['/', 'Focus search. Escape clears it.'],
    ['S', 'Cycle the sort order. Select a column heading to reverse it.'],
    ['W', 'View dependency routes from the roots.'],
    ['Y', 'Copy the full store path.'],
    ['?', 'Show this help. Escape closes it.'],
  ]) {
    const item = element('div', 'help-item');
    item.append(element('strong','',title), element('span','',description));
    content.append(item);
  }
}

async function copyPath() {
  if (!rows.length) return;
  const path = nodes[rows[selected].id].path;
  try {
    await navigator.clipboard.writeText(path);
    notice('Store path copied');
  } catch {
    const content = openDialog('Copy store path');
    const input = element('textarea');
    input.value = path;
    input.readOnly = true;
    input.setAttribute('aria-label', 'Store path');
    content.append(input);
    input.select();
  }
}

function sortBy(key, reverse = false) {
  descending = reverse && order === key ? !descending : key !== 'name';
  order = key;
  rebuild(rows[selected]?.key);
}
function changeView(mode) {
  const row = rows[selected];
  const wasFlat = flat();
  search.value = query = '';
  view = mode;
  if (mode === 'tree' && wasFlat && row) reveal(shortest(row.id));
  else rebuild(mode === 'all' && row ? String(row.id) : row?.key);
}
function updateSearch() {
  if (!query) beforeSearch = rows[selected]?.key;
  query = search.value.trim().toLowerCase();
  rebuild(query ? undefined : beforeSearch);
}
function setTheme(light) {
  document.documentElement.classList.toggle('light', light);
  $('#theme').replaceChildren(icon(light ? 'moon' : 'sun'));
}

$('#theme').onclick = () => setTheme(!document.documentElement.classList.contains('light'));
$('#help').onclick = help;
$('#copy').onclick = copyPath;
$('#routes').onclick = showRoutes;
$('#reveal').onclick = () => reveal(currentRoute());
$('#tree').onclick = () => changeView('tree');
$('#all').onclick = () => changeView('all');
$('#deps').onclick = () => { related = 'deps'; showLinks(); };
$('#parents').onclick = () => { related = 'parents'; showLinks(); };
$('#shade').onclick = $('#close').onclick = () => {
  showDetails(false);
  viewport.focus();
};
narrow.onchange = () => showDetails(false);
$('dialog button').onclick = () => dialog.close();
dialog.onclick = event => {
  if (event.target !== dialog) return;
  const r = dialog.getBoundingClientRect();
  if (event.clientX < r.left || event.clientX > r.right ||
      event.clientY < r.top || event.clientY > r.bottom) dialog.close();
};
$('#fold').onclick = () => {
  const isOpen = rows.some(row => row.open);
  expanded.clear();
  if (!isOpen) {
    for (const id of roots) if (nodes[id].refs.length) expanded.add(String(id));
  }
  rebuild(rows[selected]?.key.split('/')[0]);
};
$('#sort').onchange = event => sortBy(event.target.value);
for (const button of $$('[data-sort]')) button.onclick = () => sortBy(button.dataset.sort, true);
$('#clear').onclick = () => { search.value = ''; updateSearch(); search.focus(); };
search.oninput = updateSearch;
viewport.onclick = event => {
  const target = event.target.closest('.row');
  if (!target) return;
  const index = Number(target.dataset.index);
  if (event.target.closest('.toggle')) toggle(rows[index]);
  else select(index, true);
};
viewport.onscroll = () => paint();
new ResizeObserver(() => {
  const gutter = viewport.offsetWidth - viewport.clientWidth;
  $('.browser').style.setProperty('--gutter', gutter + 'px');
  search.placeholder = innerWidth <= 600 ? 'Search' : 'Search packages or hashes';
  paint(true);
}).observe(viewport);

document.addEventListener('keydown', event => {
  if (dialog.open || event.ctrlKey || event.metaKey || event.altKey || event.isComposing) return;
  const key = event.key;
  const typing = event.target === search;
  const row = rows[selected];
  if (key === 'Escape') {
    if ($('#details').classList.contains('open')) $('#close').click();
    else if (query || typing) {
      search.value = '';
      updateSearch();
      viewport.focus();
    }
  } else if (typing && !['ArrowDown','ArrowUp','Enter'].includes(key)) return;
  else if ($('#details').classList.contains('open')) return;
  else if (event.target.tagName === 'SELECT' || (key === 'Enter' && event.target.tagName === 'BUTTON')) return;
  else if (key === '/') { search.focus(); search.select(); }
  else if (key === '?') help();
  else if (!row) return;
  else if (key === 'w') showRoutes();
  else if (key === 'y') copyPath();
  else if (key === 's') sortBy(sortKeys[(sortKeys.indexOf(order)+1)%sortKeys.length]);
  else if (key === 'ArrowUp' || key === 'k') select(selected-1);
  else if (key === 'ArrowDown' || key === 'j') select(selected+1);
  else if (key === 'Home') select(0);
  else if (key === 'End') select(rows.length-1);
  else if (key === 'PageUp' || key === 'PageDown') {
    const page = Math.max(1, Math.floor(viewport.clientHeight/rowHeight));
    select(selected + (key === 'PageDown' ? page : -page));
  } else if (key === 'Enter') {
    if (flat()) reveal(shortest(row.id));
    else if (typing) viewport.focus();
    else if (row.open != null) toggle(row);
    else select(selected, true);
  } else if (key === 'ArrowRight' || key === 'l') {
    if (flat()) reveal(shortest(row.id));
    else if (row.open) select(selected+1);
    else toggle(row);
  } else if (key === 'ArrowLeft' || key === 'h') {
    if (row.open) toggle(row);
    else if (row.parent) select(rows.indexOf(row.parent));
  } else return;
  event.preventDefault();
});

$('#summary').textContent = nodes.length.toLocaleString() + (nodes.length === 1 ? ' path' : ' paths') + '  ·  ' + size(total);
document.title = (roots.length === 1 ? label(roots[0]) : roots.length + ' roots') + ' — nix-tree';
setTheme(false);
const firstRoot = [...rootSet].sort(compare)[0];
if (nodes[firstRoot].refs.length) expanded.add(String(firstRoot));
rebuild();
