/**
 * flatL offline docs viewer — requires FlatDocData (js/doc-data.js).
 */
(function (root) {
  'use strict';

  function escapeHtml(s) {
    return String(s)
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  function getData() {
    return root.FlatDocData || { title: 'flatL documentation', sections: [] };
  }

  function normalizeDocPath(href) {
    var parts = [];
    var segs = String(href || '')
      .split('/')
      .filter(function (s) {
        return s.length > 0 && s !== '.';
      });
    var i;
    for (i = 0; i < segs.length; i++) {
      if (segs[i] === '..') {
        parts.pop();
      } else {
        parts.push(segs[i]);
      }
    }
    return parts.join('/');
  }

  function sectionIdForHref(href) {
    var target = normalizeDocPath(href.replace(/#.*$/, ''));
    var data = getData();
    var sections = data.sections || [];
    var i;
    if (!target) {
      return null;
    }
    for (i = 0; i < sections.length; i++) {
      if (sections[i].file === target) {
        return sections[i].id;
      }
    }
    for (i = 0; i < sections.length; i++) {
      var f = sections[i].file || '';
      if (f.endsWith('/' + target) || f === target) {
        return sections[i].id;
      }
    }
    return null;
  }

  function inlineFormat(text) {
    var s = escapeHtml(String(text));
    s = s.replace(/`([^`]+)`/g, '<code>$1</code>');
    s = s.replace(/\*\*([^*]+)\*\*/g, '<strong>$1</strong>');
    s = s.replace(/\[([^\]]+)\]\(([^)]+)\)/g, function (_, label, href) {
      var h = String(href);
      if (/^https?:\/\//i.test(h)) {
        return (
          '<a href="' +
          escapeHtml(h) +
          '" target="_blank" rel="noopener">' +
          escapeHtml(label) +
          '</a>'
        );
      }
      if (/\.md(\#|$)/i.test(h) || h.indexOf('.md#') >= 0) {
        var sid = sectionIdForHref(h);
        if (sid) {
          return (
            '<a href="#' +
            escapeHtml(sid) +
            '" data-doc-section="' +
            escapeHtml(sid) +
            '">' +
            escapeHtml(label) +
            '</a>'
          );
        }
      }
      if (h.charAt(0) === '#') {
        return (
          '<a href="' +
          escapeHtml(h) +
          '" data-doc-hash="' +
          escapeHtml(h.slice(1)) +
          '">' +
          escapeHtml(label) +
          '</a>'
        );
      }
      return (
        '<a href="' +
        escapeHtml(h) +
        '" target="_blank" rel="noopener">' +
        escapeHtml(label) +
        '</a>'
      );
    });
    return s;
  }

  function normalizeTableHeader(text) {
    return String(text || '')
      .replace(/`/g, '')
      .trim()
      .toLowerCase();
  }

  function isApiSignatureTable(headers) {
    var j;
    if (!headers || headers.length < 3) {
      return false;
    }
    if (normalizeTableHeader(headers[0]) !== 'call') {
      return false;
    }
    for (j = 1; j < headers.length; j++) {
      var h = normalizeTableHeader(headers[j]);
      if (h === 'returns' || h === 'args' || h.indexOf('panic') === 0) {
        return true;
      }
    }
    return false;
  }

  function apiTableCellClass(headers, colIndex) {
    var h = normalizeTableHeader(headers[colIndex]);
    if (h === 'call' || h === 'returns' || h === 'args') {
      return ' docs-td-nowrap';
    }
    if (h.indexOf('panic') === 0 || h === 'when') {
      return ' docs-td-wrap';
    }
    return '';
  }

  function mdToHtml(md) {
    var lines = String(md || '').replace(/\r\n/g, '\n').split('\n');
    var html = [];
    var i = 0;
    var inCode = false;
    var codeBuf = [];
    var listType = null;

    function closeList() {
      if (listType) {
        html.push(listType === 'ul' ? '</ul>' : '</ol>');
        listType = null;
      }
    }

    while (i < lines.length) {
      var line = lines[i];

      if (/^\s*<!--[\s\S]*?-->\s*$/.test(line)) {
        i++;
        continue;
      }

      if (inCode) {
        if (/^```/.test(line)) {
          html.push('<pre><code>' + escapeHtml(codeBuf.join('\n')) + '</code></pre>');
          codeBuf = [];
          inCode = false;
        } else {
          codeBuf.push(line);
        }
        i++;
        continue;
      }

      if (/^```/.test(line)) {
        closeList();
        inCode = true;
        codeBuf = [];
        i++;
        continue;
      }

      var hm = line.match(/^(#{1,3})\s+(.+)$/);
      if (hm) {
        closeList();
        var level = hm[1].length;
        var title = hm[2].trim();
        var hid = title
          .toLowerCase()
          .replace(/[^\w\u00C0-\u024f]+/g, '-')
          .replace(/^-|-$/g, '');
        html.push(
          '<h' + level + ' id="doc-' + hid + '">' + inlineFormat(title) + '</h' + level + '>'
        );
        i++;
        continue;
      }

      var ul = line.match(/^\s*[-*]\s+(.+)$/);
      if (ul) {
        if (listType !== 'ul') {
          closeList();
          html.push('<ul>');
          listType = 'ul';
        }
        html.push('<li>' + inlineFormat(ul[1]) + '</li>');
        i++;
        continue;
      }

      if (/^\s*\|/.test(line) && i + 1 < lines.length && /^\s*\|?\s*:?-+:?\s*\|/.test(lines[i + 1])) {
        closeList();
        function parseRow(row) {
          return row
            .replace(/^\s*\|/, '')
            .replace(/\|\s*$/, '')
            .split('|')
            .map(function (c) {
              return c.trim();
            });
        }
        var headers = parseRow(line);
        i += 2;
        var rows = [];
        while (i < lines.length && /^\s*\|/.test(lines[i])) {
          rows.push(parseRow(lines[i]));
          i++;
        }
        var apiTable = isApiSignatureTable(headers);
        html.push(
          '<div class="docs-table-wrap' +
            (apiTable ? ' docs-table-wrap--api' : '') +
            '"><table><thead><tr>'
        );
        html.push(
          headers
            .map(function (h, colIndex) {
              var cls = apiTable ? apiTableCellClass(headers, colIndex).trim() : '';
              return '<th' + (cls ? ' class="' + cls + '"' : '') + '>' + inlineFormat(h) + '</th>';
            })
            .join('')
        );
        html.push('</tr></thead><tbody>');
        rows.forEach(function (r) {
          html.push(
            '<tr>' +
              r
                .map(function (c, colIndex) {
                  var cls = apiTable ? apiTableCellClass(headers, colIndex).trim() : '';
                  return (
                    '<td' +
                    (cls ? ' class="' + cls + '"' : '') +
                    '>' +
                    inlineFormat(c) +
                    '</td>'
                  );
                })
                .join('') +
              '</tr>'
          );
        });
        html.push('</tbody></table></div>');
        continue;
      }

      var ol = line.match(/^\s*\d+\.\s+(.+)$/);
      if (ol) {
        if (listType !== 'ol') {
          closeList();
          html.push('<ol>');
          listType = 'ol';
        }
        html.push('<li>' + inlineFormat(ol[1]) + '</li>');
        i++;
        continue;
      }

      if (/^\s*$/.test(line)) {
        closeList();
        i++;
        continue;
      }

      closeList();
      html.push('<p>' + inlineFormat(line) + '</p>');
      i++;
    }
    closeList();
    if (inCode) {
      html.push('<pre><code>' + escapeHtml(codeBuf.join('\n')) + '</code></pre>');
    }
    return html.join('\n');
  }

  function bindContentLinks(content) {
    content.querySelectorAll('a[data-doc-section]').forEach(function (a) {
      a.addEventListener('click', function (ev) {
        ev.preventDefault();
        showSection(a.getAttribute('data-doc-section'));
        location.hash = a.getAttribute('data-doc-section');
      });
    });
    content.querySelectorAll('a[data-doc-hash]').forEach(function (a) {
      a.addEventListener('click', function (ev) {
        ev.preventDefault();
        var targetId = a.getAttribute('data-doc-hash');
        var el =
          document.getElementById('doc-' + targetId) || document.getElementById(targetId);
        if (el) {
          el.scrollIntoView({ behavior: 'smooth', block: 'start' });
        }
      });
    });
  }

  function isMobileNav() {
    return window.matchMedia('(max-width: 47.99rem)').matches;
  }

  function setNavOpen(open) {
    var toc = document.getElementById('docs-toc');
    var backdrop = document.getElementById('docs-nav-backdrop');
    var btn = document.getElementById('docs-nav-toggle');
    if (toc) {
      toc.classList.toggle('docs-toc--open', open);
    }
    document.body.classList.toggle('docs-nav-open', open);
    if (backdrop) {
      backdrop.hidden = !open;
    }
    if (btn) {
      btn.setAttribute('aria-expanded', open ? 'true' : 'false');
    }
  }

  function closeNavIfMobile() {
    if (isMobileNav()) {
      setNavOpen(false);
    }
  }

  function bindMobileNav() {
    var btn = document.getElementById('docs-nav-toggle');
    var backdrop = document.getElementById('docs-nav-backdrop');
    if (btn) {
      btn.addEventListener('click', function () {
        var toc = document.getElementById('docs-toc');
        var open = !(toc && toc.classList.contains('docs-toc--open'));
        setNavOpen(open);
      });
    }
    if (backdrop) {
      backdrop.addEventListener('click', function () {
        setNavOpen(false);
      });
    }
    window.addEventListener('resize', function () {
      if (!isMobileNav()) {
        setNavOpen(false);
      }
    });
  }

  function sectionById(id) {
    var sections = getData().sections || [];
    var i;
    for (i = 0; i < sections.length; i++) {
      if (sections[i].id === id) {
        return sections[i];
      }
    }
    return null;
  }

  function setTocActive(id) {
    var toc = document.getElementById('docs-toc');
    if (!toc) {
      return;
    }
    toc.querySelectorAll('.docs-toc-home, .docs-toc-item').forEach(function (b) {
      var match = b.getAttribute('data-id') === id;
      var isHome = !id && b.classList.contains('docs-toc-home');
      b.classList.toggle('active', match || isHome);
    });
  }

  function showIndexPage() {
    var data = getData();
    var content = document.getElementById('docs-content');
    var nav = data.navigation || [];
    var html = [];
    var g;
    var i;
    if (!content) {
      return;
    }
    html.push('<div class="docs-index">');
    html.push('<h1 class="docs-index-lead">Topics</h1>');
    html.push('<p class="docs-index-hint">Use search or open a group in the menu.</p>');
    for (g = 0; g < nav.length; g++) {
      html.push('<section class="docs-index-group"><h2>' + escapeHtml(nav[g].title) + '</h2><ul>');
      for (i = 0; i < (nav[g].items || []).length; i++) {
        var sid = nav[g].items[i];
        var sec = sectionById(sid);
        if (!sec) {
          continue;
        }
        html.push(
          '<li><a href="#' +
            escapeHtml(sid) +
            '" data-doc-section="' +
            escapeHtml(sid) +
            '">' +
            escapeHtml(sec.label || sid) +
            '</a></li>'
        );
      }
      html.push('</ul></section>');
    }
    html.push('</div>');
    content.innerHTML = html.join('');
    content.scrollTop = 0;
    bindContentLinks(content);
    setTocActive(null);
    closeNavIfMobile();
  }

  function showSection(id) {
    var data = getData();
    var sections = data.sections || [];
    var sec =
      sections.find(function (s) {
        return s.id === id;
      }) || sections[0];
    var content = document.getElementById('docs-content');
    var title = document.getElementById('site-title');

    if (title) {
      title.textContent = sec ? sec.label || data.title : data.title || 'flatL documentation';
    }
    setTocActive(sec ? sec.id : id);
    if (!content) {
      return;
    }
    if (!sec) {
      content.innerHTML =
        '<p class="docs-stub">No sections. Run <code>make docs</code> from the repository root.</p>';
      return;
    }
    content.innerHTML = mdToHtml(sec.markdown);
    content.scrollTop = 0;
    bindContentLinks(content);
    closeNavIfMobile();
  }

  function renderToc() {
    var data = getData();
    var toc = document.getElementById('docs-toc');
    var nav = data.navigation;
    var sections = data.sections || [];
    var g;
    var i;
    if (!toc) {
      return;
    }
    toc.innerHTML = '';
    var home = document.createElement('button');
    home.type = 'button';
    home.className = 'docs-toc-home';
    home.textContent = 'All topics';
    home.onclick = function () {
      showIndexPage();
      location.hash = '';
    };
    toc.appendChild(home);

    function appendSectionButton(parent, sec) {
      var b = document.createElement('button');
      b.type = 'button';
      b.className = 'docs-toc-item';
      b.textContent = sec.label || sec.id;
      b.setAttribute('data-id', sec.id);
      b.onclick = function () {
        showSection(sec.id);
        location.hash = sec.id;
      };
      parent.appendChild(b);
    }

    if (nav && nav.length) {
      for (g = 0; g < nav.length; g++) {
        var wrap = document.createElement('div');
        wrap.className = 'docs-toc-group';
        var titleBtn = document.createElement('button');
        titleBtn.type = 'button';
        titleBtn.className = 'docs-toc-group-title';
        titleBtn.textContent = nav[g].title;
        titleBtn.setAttribute('aria-expanded', 'true');
        var items = document.createElement('div');
        items.className = 'docs-toc-group-items';
        titleBtn.onclick = function (btn, panel) {
          return function () {
            var open = btn.getAttribute('aria-expanded') === 'true';
            btn.setAttribute('aria-expanded', open ? 'false' : 'true');
            panel.hidden = open;
          };
        }(titleBtn, items);
        for (i = 0; i < (nav[g].items || []).length; i++) {
          var sec = sectionById(nav[g].items[i]);
          if (sec) {
            appendSectionButton(items, sec);
          }
        }
        wrap.appendChild(titleBtn);
        wrap.appendChild(items);
        toc.appendChild(wrap);
      }
    } else {
      for (i = 0; i < sections.length; i++) {
        appendSectionButton(toc, sections[i]);
      }
    }
  }

  var docSearchResults = [];
  var docSearchActiveIndex = -1;
  var docSearchIndex = null;

  function closeDocSearchMenu() {
    var menu = document.getElementById('docs-search-menu');
    var input = document.getElementById('docs-search-input');
    if (!menu) {
      return;
    }
    menu.hidden = true;
    menu.innerHTML = '';
    docSearchActiveIndex = -1;
    docSearchResults = [];
    if (input) {
      input.setAttribute('aria-expanded', 'false');
    }
  }

  function selectDocSearchResult(index) {
    var entry = docSearchResults[index];
    var input = document.getElementById('docs-search-input');
    if (!entry) {
      return;
    }
    closeDocSearchMenu();
    if (input) {
      input.value = '';
      input.blur();
    }
    showSection(entry.id);
    location.hash = entry.id;
  }

  function renderDocSearchMenu(query) {
    var Search = root.FlatDocSearch;
    var menu = document.getElementById('docs-search-menu');
    var input = document.getElementById('docs-search-input');
    if (!Search || !menu || !input || !docSearchIndex) {
      return;
    }
    docSearchResults = Search.filterDocSearch(docSearchIndex, query);
    docSearchActiveIndex = docSearchResults.length ? 0 : -1;
    if (!docSearchResults.length) {
      menu.innerHTML = '<li class="docs-search-empty">No matching topics</li>';
      menu.hidden = false;
      input.setAttribute('aria-expanded', 'true');
      return;
    }
    menu.innerHTML = docSearchResults
      .map(function (entry, idx) {
        var active = idx === docSearchActiveIndex ? ' docs-search-active' : '';
        return (
          '<li class="' +
          active +
          '" role="option"><button type="button" data-index="' +
          idx +
          '">' +
          escapeHtml(entry.label) +
          '<span class="docs-search-section">' +
          escapeHtml(entry.group) +
          '</span></button></li>'
        );
      })
      .join('');
    menu.hidden = false;
    input.setAttribute('aria-expanded', 'true');
    menu.querySelectorAll('button[data-index]').forEach(function (btn) {
      btn.addEventListener('click', function () {
        selectDocSearchResult(parseInt(btn.getAttribute('data-index'), 10));
      });
    });
  }

  function bindDocSearch() {
    var Search = root.FlatDocSearch;
    var input = document.getElementById('docs-search-input');
    var menu = document.getElementById('docs-search-menu');
    var wrap = document.getElementById('docs-search');
    if (!Search || !input || !menu) {
      return;
    }
    docSearchIndex = Search.buildIndexFromSections(getData().sections || []);
    input.addEventListener('input', function () {
      renderDocSearchMenu(input.value);
    });
    input.addEventListener('focus', function () {
      renderDocSearchMenu(input.value);
    });
    input.addEventListener('keydown', function (ev) {
      if (ev.key === 'Escape') {
        closeDocSearchMenu();
        input.blur();
        return;
      }
      if (ev.key === 'ArrowDown' && !menu.hidden && docSearchResults.length) {
        ev.preventDefault();
        docSearchActiveIndex = Math.min(docSearchActiveIndex + 1, docSearchResults.length - 1);
        renderDocSearchMenu(input.value);
        return;
      }
      if (ev.key === 'ArrowUp' && !menu.hidden && docSearchResults.length) {
        ev.preventDefault();
        docSearchActiveIndex = Math.max(docSearchActiveIndex - 1, 0);
        renderDocSearchMenu(input.value);
        return;
      }
      if (ev.key === 'Enter') {
        ev.preventDefault();
        if (!menu.hidden && docSearchActiveIndex >= 0) {
          selectDocSearchResult(docSearchActiveIndex);
        } else {
          var first = Search.filterDocSearch(docSearchIndex, input.value)[0];
          if (first) {
            docSearchResults = [first];
            selectDocSearchResult(0);
          }
        }
      }
    });
    input.addEventListener('blur', function () {
      setTimeout(closeDocSearchMenu, 150);
    });
    menu.addEventListener('mousedown', function (ev) {
      ev.preventDefault();
    });
    document.addEventListener('click', function (ev) {
      if (wrap && !wrap.contains(ev.target)) {
        closeDocSearchMenu();
      }
    });
  }

  function initFromHash() {
    var h = (location.hash || '').replace(/^#/, '');
    var sections = getData().sections || [];
    if (h && sections.some(function (s) { return s.id === h; })) {
      showSection(h);
    } else {
      showIndexPage();
    }
  }

  function init() {
    renderToc();
    bindMobileNav();
    bindDocSearch();
    initFromHash();
    window.addEventListener('hashchange', initFromHash);
  }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }

  root.FlatDocViewer = { mdToHtml: mdToHtml, showSection: showSection };
})(typeof globalThis !== 'undefined' ? globalThis : this);
