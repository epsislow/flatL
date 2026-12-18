/**
 * Doc viewer search index + ranking (offline flatL docs).
 */
(function (root) {
  'use strict';

  function primaryTokens(entry) {
    return (entry.primaryHaystack || '').split(/\s+/).filter(Boolean);
  }

  function buildEntry(entry) {
    const stem = (entry.file || '').replace(/\.md$/i, '').split('/').pop() || '';
    const primaryRaw = entry.searchPrimary ? String(entry.searchPrimary) : '';
    const extra = entry.searchExtra ? ' ' + entry.searchExtra : '';
    const secondaryBase = (
      (entry.label || '') +
      ' ' +
      (entry.id || '').replace(/-/g, ' ') +
      ' ' +
      stem +
      ' ' +
      stem.replace(/[._]/g, ' ') +
      extra +
      ' ' +
      (entry.group || '')
    ).trim();
    const primaryHaystack = primaryRaw.toLowerCase().trim();
    const secondaryHaystack = secondaryBase.toLowerCase();
    return {
      id: entry.id,
      label: entry.label,
      group: entry.group || '',
      primaryHaystack: primaryHaystack,
      secondaryHaystack: secondaryHaystack,
      haystack: (primaryHaystack + ' ' + secondaryHaystack).trim()
    };
  }

  function buildIndexFromSections(sections) {
    return (sections || []).map(function (sec) {
      return buildEntry(sec);
    });
  }

  function primaryMatchesQuery(entry, query, mode) {
    const tokens = primaryTokens(entry);
    let i;
    for (i = 0; i < tokens.length; i++) {
      const t = tokens[i];
      if (mode === 'exact' && t === query) return true;
      if (mode === 'prefix' && t.startsWith(query)) return true;
      if (mode === 'includes' && t.indexOf(query) !== -1) return true;
    }
    return false;
  }

  function docSearchRank(entry, query) {
    const label = (entry.label || '').toLowerCase();
    const id = (entry.id || '').toLowerCase();
    const secondary = entry.secondaryHaystack || entry.haystack || '';

    if (label === query || id === query || primaryMatchesQuery(entry, query, 'exact')) return 0;
    if (label.startsWith(query) || id.startsWith(query) || primaryMatchesQuery(entry, query, 'prefix')) {
      return 1;
    }
    if (label.indexOf(query) !== -1 || id.indexOf(query) !== -1) return 2;
    if (primaryMatchesQuery(entry, query, 'includes')) return 2;
    if (secondary.indexOf(query) !== -1) return 3;
    return 4;
  }

  function filterDocSearch(index, query) {
    const q = String(query || '').trim().toLowerCase();
    if (!q) return index.slice(0, 24);
    const tokens = q.split(/\s+/).filter(Boolean);
    const list = index.filter(function (entry) {
      return tokens.every(function (token) {
        return entry.haystack.indexOf(token) !== -1;
      });
    });
    list.sort(function (a, b) {
      const ra = docSearchRank(a, q);
      const rb = docSearchRank(b, q);
      if (ra !== rb) return ra - rb;
      return (a.label || '').localeCompare(b.label || '', undefined, { sensitivity: 'base' });
    });
    return list.slice(0, 40);
  }

  root.FlatDocSearch = {
    buildIndexFromSections: buildIndexFromSections,
    filterDocSearch: filterDocSearch,
    docSearchRank: docSearchRank
  };
})(typeof globalThis !== 'undefined' ? globalThis : this);