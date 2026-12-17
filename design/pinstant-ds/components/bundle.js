/* @ds-bundle: {"format":4,"namespace":"Pinstant","components":[{"name":"Icon"}]} */
(function () {
  var C = function (cx, cy, r) { return '<circle cx="' + cx + '" cy="' + cy + '" r="' + r + '"/>'; };
  var P = function (d) { return '<path d="' + d + '"/>'; };
  var cloud = 'M7 18.5h10a4 4 0 0 0 .6-7.95A6 6 0 0 0 6.2 9.6 4.5 4.5 0 0 0 7 18.5z';
  var sd = 'M7 3h8.5L19 6.5V20a1 1 0 0 1-1 1H7a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1z';
  var icons = {
    play: P('M7.5 4.8v14.4a.8.8 0 0 0 1.2.7l11.4-7.2a.8.8 0 0 0 0-1.4L8.7 4.1a.8.8 0 0 0-1.2.7z'),
    pause: P('M8 5v14M16 5v14'),
    info: C(12, 12, 9) + P('M12 11v6M12 7.6v.01'),
    x: P('M6 6l12 12M18 6L6 18'),
    card: P(sd) + P('M10 3v4M13 3v4M16 4.5V7'),
    'card-missing': P(sd) + P('M3 3l18 18'),
    wired: P('M12 3v5M5 14v-3h14v3') + P('M3 14h4v6H3zM10 14h4v6h-4zM17 14h4v6h-4z'),
    offline: P('M12 3v5M5 14v-3h14v3') + P('M3 14h4v6H3zM10 14h4v6h-4zM17 14h4v6h-4z') + P('M2 2l20 20'),
    cloud: P(cloud),
    'cloud-check': P(cloud) + P('M9.3 13.6l2 2 3.6-3.7'),
    'cloud-sync': P(cloud) + P('M12 10.5v5.5M9.8 13.8l2.2 2.2 2.2-2.2'),
    'cloud-off': P(cloud) + P('M3 3l18 18'),
    download: P('M12 4v11M7 10l5 5 5-5M5 20h14'),
    update: P('M12 20V9M7 14l5-5 5 5M5 4h14'),
    star: '<path class="fill" d="M12 3.5l2.6 5.3 5.9.9-4.2 4.1 1 5.8L12 16.9l-5.3 2.7 1-5.8-4.2-4.1 5.9-.9z"/>',
    sparkle: '<path class="fill" d="M12 2.5l2 6.2 6.5 1.8-6.5 1.8-2 6.2-2-6.2L3.5 10.5 10 8.7z"/>' + P('M19 16v5M16.5 18.5h5'),
    check: P('M5 12.5l4.5 4.5L19 7.5'),
    trash: P('M4 7h16M10 11v6M14 11v6M6 7l1 13h10l1-13M9 7V4h6v3'),
    globe: C(12, 12, 9) + P('M3 12h18M12 3c3 3.5 3 14.5 0 18M12 3c-3 3.5-3 14.5 0 18'),
    code: P('M8 7l-5 5 5 5M16 7l5 5-5 5'),
    search: C(11, 11, 7) + P('M20.5 20.5l-4.5-4.5'),
    gear: C(12, 12, 3.2) + P('M12 2.5v3M12 18.5v3M2.5 12h3M18.5 12h3M5.3 5.3l2.1 2.1M16.6 16.6l2.1 2.1M5.3 18.7l2.1-2.1M16.6 7.4l2.1-2.1'),
    home: P('M3.5 11L12 4l8.5 7v9.5h-5.5v-6h-6v6H3.5z'),
    user: C(12, 8, 4) + P('M4 21c1.5-4 4.5-6 8-6s6.5 2 8 6'),
    users: C(9, 8, 3.5) + P('M2.5 20c1.2-3.5 3.6-5.2 6.5-5.2s5.3 1.7 6.5 5.2') + P('M15.5 4.8a3.5 3.5 0 0 1 0 6.6M18 14.8c1.7.7 2.9 2.4 3.5 5.2'),
    message: P('M4 5h16v11H9.5L4 20.5z'),
    'user-plus': C(10, 8, 4) + P('M2.5 21c1.5-4 4.3-6 7.5-6s6 2 7.5 6M19 7v6M16 10h6'),
    camera: P('M4 8h3.2l2-3h5.6l2 3H20v11H4z') + C(12, 13, 3.5),
    bug: P('M8 10h8v6a4 4 0 0 1-8 0zM9.5 10V8a2.5 2.5 0 0 1 5 0v2M3.5 13h4.5M16 13h4.5M5 19l3-2M19 19l-3-2M5 7.5l3 2.5M19 7.5l-3 2.5'),
    alert: P('M12 3.5l9.5 17h-19z') + P('M12 10v5M12 17.8v.01'),
    refresh: P('M20 11.5a8 8 0 1 1-2.3-5.6M20 4v6h-6'),
    chevron: P('M9 5l7 7-7 7'),
    'folder-plus': P('M3 6h6l2 2h10v11H3z') + P('M12 11v6M9 14h6'),
    clock: C(12, 12, 9) + P('M12 7v5l3.2 2'),
    keyboard: P('M2.5 7h19v11h-19z') + P('M6 10.5h.01M9.5 10.5h.01M13 10.5h.01M16.5 10.5h.01M7 14.5h10'),
    gamepad: P('M7 7h10a5 5 0 0 1 5 5v1.5a3.2 3.2 0 0 1-5.8 1.9L14.5 13h-5l-1.7 2.4A3.2 3.2 0 0 1 2 13.5V12a5 5 0 0 1 5-5z') + P('M7.5 9.5v4M5.5 11.5h4M16 10.5h.01M18 12.5h.01'),
    power: P('M12 3v8M6.3 6.6a8 8 0 1 0 11.4 0'),
    moon: P('M20 14.5A8 8 0 0 1 9.5 4a8 8 0 1 0 10.5 10.5z'),
    tv: P('M3 5h18v12H3zM8 21h8'),
    thermo: P('M10 13.5V5a2 2 0 0 1 4 0v8.5a4 4 0 1 1-4 0z'),
    plus: P('M12 5v14M5 12h14'),
    link: P('M10 14a4.5 4.5 0 0 0 6.4 0l3-3a4.5 4.5 0 0 0-6.4-6.4l-1 1M14 10a4.5 4.5 0 0 0-6.4 0l-3 3a4.5 4.5 0 0 0 6.4 6.4l1-1'),
    history: P('M3.5 12a8.5 8.5 0 1 0 2.5-6M3.5 4v4h4') + P('M12 8v4.5l3 2'),
    sliders: P('M4 7h10M18 7h2M4 17h4M12 17h8') + C(16, 7, 2) + C(10, 17, 2),
    volume: P('M4 9.5h3.5L12 5.5v13l-4.5-4H4zM16 9a4.5 4.5 0 0 1 0 6M18.5 6.5a8 8 0 0 1 0 11'),
    ready: C(12, 12, 9) + P('M8 12.3l2.8 2.8L16.2 9.6'),
    cartridge: P('M4 3h14l2 2v12h-2v4H6v-4H4zM8 3v8h8V3M6 17h12'),
    apps: P('M3.5 3.5h6v6h-6zM14.5 3.5h6v6h-6zM3.5 14.5h6v6h-6zM14.5 14.5h6v6h-6z'),
    store: P('M4.5 8h15l1 11a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2zM8.5 10V6a3.5 3.5 0 0 1 7 0v4'),
    more: C(4.5, 12, .8) + C(12, 12, .8) + C(19.5, 12, .8),
    settings: P('M9.6 4.9L10.0 1.9L14.0 1.9L14.4 4.9L16.9 6.3L19.7 5.3L21.7 8.7L19.4 10.6L19.4 13.4L21.7 15.3L19.7 18.7L16.9 17.7L14.4 19.1L14.0 22.1L10.0 22.1L9.6 19.1L7.1 17.7L4.3 18.7L2.3 15.3L4.6 13.4L4.6 10.6L2.3 8.7L4.3 5.3L7.1 6.3z') + C(12, 12, 3.1)
  };
  function icon(name, cls) {
    var body = icons[name] || icons.info;
    return '<svg class="ps-ico' + (cls ? ' ' + cls : '') + '" viewBox="0 0 24 24" aria-hidden="true">' + body.replace(/class="fill"/g, 'fill="currentColor" stroke="none"') + '</svg>';
  }
  function hydrate(root) {
    var els = (root || document).querySelectorAll('i[data-ic]');
    for (var i = 0; i < els.length; i++) {
      var el = els[i];
      var tmp = document.createElement('span');
      tmp.innerHTML = icon(el.getAttribute('data-ic'), el.className);
      var svg = tmp.firstChild;
      if (el.getAttribute('style')) svg.setAttribute('style', el.getAttribute('style'));
      el.parentNode.replaceChild(svg, el);
    }
  }
  function qr(el, n, seed) {
    n = n || 25; var s = seed || 7, html = '';
    function rnd() { s = (s * 9301 + 49297) % 233280; return s / 233280; }
    function finder(r, c) { var rr = r % (n - 7), cc = c % (n - 7); if (!((r < 7 || r >= n - 7) && (c < 7 || c >= n - 7)) || (r >= n - 7 && c >= n - 7)) return -1; var y = r < 7 ? r : r - (n - 7), x = c < 7 ? c : c - (n - 7); return (y === 0 || y === 6 || x === 0 || x === 6 || (y > 1 && y < 5 && x > 1 && x < 5)) ? 1 : 0; }
    el.style.display = 'grid'; el.style.gridTemplateColumns = 'repeat(' + n + ',1fr)';
    for (var r = 0; r < n; r++) for (var c = 0; c < n; c++) { var f = finder(r, c); var on = f === -1 ? rnd() > 0.52 : f === 1; html += '<i style="background:' + (on ? '#0b0e13' : 'transparent') + '"></i>'; }
    el.innerHTML = html;
  }
  window.Pinstant = { icons: icons, icon: icon, hydrate: hydrate, qr: qr };
  if (document.readyState !== 'loading') hydrate(); else document.addEventListener('DOMContentLoaded', function () { hydrate(); });
})();
