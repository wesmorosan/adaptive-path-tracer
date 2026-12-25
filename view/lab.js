// Interface of the gallery and the render workbench: scene list, comparison divider and render controls.

(() => {
  'use strict';
  const $ = id => document.getElementById(id);
  const gallery = window.TRANSPORT_GALLERY || [];
  const modes = {
    adaptive: 'Adaptive transport',
    mis: 'MIS path tracing',
    pt: 'BSDF path tracing',
    ris: 'Local reservoir sampling',
    spatial: 'Spatial reservoir reuse',
    hybrid: 'Fixed hybrid'
  };
  const options = [
    ['denoised', 'Denoised beauty', 'Intel Open Image Denoise applied to the high-sample linear RGB film.'],
    ['beauty', 'Raw beauty', 'High-sample adaptive rendering, before denoising.'],
    ['split', 'Compare', 'Drag the divider to compare the MIS baseline with adaptive transport.'],
    ['adaptive', 'Adaptive', 'Adaptive transport benchmark image.'],
    ['baseline', 'MIS', 'Baseline path tracing with multiple importance sampling.'],
    [
      'route', 'Routing map',
      'Tile colors show direct-light selection. Pink marks an independent caustic-gather decision at the primary receiver. Its strength indicates how often that gather was used.'
    ],
    ['reference', 'Reference', 'Independent high-sample reference.'],
    [
      'shadowDetail', 'Shadow detail (+9 EV)',
      'The same 768-spp reference exposed nine stops brighter to reveal light bouncing from the cabinet. Benchmark images and scores use 0 EV.'
    ]
  ];
  const colors = [
    ['#4780ae', 'MIS'], ['#e9ae43', 'Local RIS'], ['#2ab6a7', 'Spatial reuse'], ['#e87baa', 'Caustic gather']
  ];
  let selected = 0, selectedView = '', setup, state = 'idle', resultFiles, resultStats, timer,
      lastCompleted = '';
  const inspectorHint =
      'Click or tap a tile to inspect the direct-light decision. Use Enter to inspect the center tile.';

  function newButton(label, fn) {
    const b = document.createElement('button');
    b.type = 'button';
    b.textContent = label;
    b.addEventListener('click', fn);
    return b;
  }
  function legend(id) {
    for (const [color, label] of colors) {
      const span = document.createElement('span'), swatch = document.createElement('i');
      swatch.style.backgroundColor = color;
      span.append(swatch, document.createTextNode(label));
      $(id).append(span);
    }
  }
  legend('gallery-legend');
  legend('result-legend');
  function inspectable(image, label, stats) {
    const active = !!(stats && stats.routes && stats.tile);
    image.classList.toggle('inspectable', active);
    image.tabIndex = active ? 0 : -1;
    label.hidden = !active;
    if (!active) {
      image.onclick = image.onkeydown = null;
      return;
    }
    label.textContent = inspectorHint;
    const read = (px, py) => {
      const x = Math.max(0, Math.min(stats.width - 1, Math.floor(px * stats.width)));
      const y = Math.max(0, Math.min(stats.height - 1, Math.floor(py * stats.height)));
      const col = Math.floor(x / stats.tile), row = Math.floor(y / stats.tile);
      const idx = row * stats.tile_cols + col;
      const names = {mis: 'MIS', ris: 'Local RIS', spatial: 'Spatial reuse', pt: 'BSDF path tracing'};
      const method = stats.routes[idx], scores = stats.pilot_scores?.[idx];
      let text = `Tile ${col + 1}, ${row + 1} · ${names[method] || method}. `;
      if (stats.pilot_rays > 0 && scores && scores.some(v => v > 0)) {
        text += `Pilot scores (scene-linear RGB variance × relative work units): MIS ${
            scores[0].toPrecision(3)}, local RIS ${scores[1].toPrecision(3)}, spatial reuse ${
            scores[2].toPrecision(3)}. The policy favors lower scores and applies a switching margin.`;
      } else if (stats.pilot_rays > 0)
        text += 'No pilot evidence favored an alternative for this tile.';
      else
        text += 'This render uses a fixed direct-light method.';
      label.textContent = text;
    };
    image.onclick = event => {
      const r = image.getBoundingClientRect();
      read((event.clientX - r.left) / r.width, (event.clientY - r.top) / r.height);
    };
    image.onkeydown = event => {
      if (event.key === 'Enter' || event.key === ' ') {
        event.preventDefault();
        read(.5, .5);
      }
    };
  }
  const friendly = s => s.replace(/[_-]/g, ' ').replace(/\b[a-z]/g, c => c.toUpperCase());
  function setPage(name) {
    const live = name === 'render';
    $('gallery-page').hidden = live;
    $('render-page').hidden = !live;
    for (const page of ['gallery', 'render']) {
      if (page === name)
        $('nav-' + page).setAttribute('aria-current', 'page');
      else
        $('nav-' + page).removeAttribute('aria-current');
    }
  }
  function go(page) {
    location.hash = page;
    setPage(page);
  }
  $('nav-gallery').onclick = () => go('gallery');
  $('nav-render').onclick = () => go('render');
  window.addEventListener('hashchange', () => setPage(location.hash === '#render' ? 'render' : 'gallery'));
  setPage(location.hash === '#render' ? 'render' : 'gallery');

  function setSplit() {
    const value = Number($('split').value);
    $('image-overlay').style.clipPath = `inset(0 ${100 - value}% 0 0)`;
    $('split-line').style.left = value + '%';
    $('split').setAttribute('aria-valuetext', `${value}% baseline`);
  }
  $('split').oninput = setSplit;
  function available(scene, key) { return key === 'split' ? scene.baseline && scene.adaptive : scene[key]; }
  function view(key) {
    const scene = gallery[selected];
    if (!scene) return;
    selectedView = key;
    const split = key === 'split', path = split ? scene.adaptive : scene[key];
    $('image-main').src = path;
    $('image-main').alt = `${scene.title || scene.scene}, ${
        key === 'split' ? 'adaptive rendering' : options.find(option => option[0] === key)[1]}`;
    for (const id of ['image-overlay', 'split-line', 'split-labels', 'split'])
      $(id).classList.toggle('hide', !split);
    if (split) {
      $('image-overlay').src = scene.baseline;
      $('image-overlay').alt = 'MIS baseline on left of divider';
      setSplit();
    } else {
      $('image-overlay').removeAttribute('src');
      $('image-overlay').alt = '';
    }
    $('gallery-legend').hidden = key !== 'route';
    inspectable($('image-main'), $('gallery-inspector'), key === 'route' ? scene.routingData : null);
    const caption = options.find(option => option[0] === key)[2];
    $('gallery-caption').textContent =
        key === 'split' && scene.comparison ? caption + ' ' + scene.comparison : caption;
    $('open-image').href = path;
    $('open-image').hidden = split;
    for (const button of $('gallery-tabs').children)
      button.setAttribute('aria-pressed', String(button.dataset.key === key));
  }
  function choose(index) {
    selected = index;
    const scene = gallery[index];
    if (!scene) return;
    $('scene-title').textContent = scene.title || friendly(scene.scene);
    $('scene-description').textContent = scene.description || '';
    $('scene-meta').textContent =
        scene.meta || (Number.isFinite(scene.lights) ? `${scene.lights} emitters` : '');
    for (const [i, button] of Array.from($('scene-list').children).entries())
      button.setAttribute('aria-pressed', String(index === i));
    const tabs = $('gallery-tabs');
    tabs.replaceChildren();
    for (const [key, label] of options)
      if (available(scene, key)) {
        const button = newButton(label, () => view(key));
        button.dataset.key = key;
        tabs.append(button);
      }
    const key = selectedView && available(scene, selectedView)
        ? selectedView
        : options.find(opt => available(scene, opt[0]))?.[0];
    $('gallery-frame').hidden = !key;
    $('empty-gallery').hidden = !!key;
    if (key) view(key);
  }
  for (const [index, scene] of gallery.entries()) {
    const button = newButton('', () => choose(index));
    button.className = 'scene-choice';
    const source = scene.denoised || scene.beauty || scene.adaptive || scene.reference || scene.baseline;
    if (source) {
      const image = new Image();
      image.src = source;
      image.alt = '';
      button.append(image);
    }
    const title = document.createElement('strong');
    title.textContent = scene.title || friendly(scene.scene);
    button.append(title);
    $('scene-list').append(button);
  }
  if (gallery.length)
    choose(0);
  else {
    $('gallery-frame').hidden = true;
    $('empty-gallery').hidden = false;
    $('open-image').hidden = true;
  }
  $('scene-render').onclick = () => {
    if (gallery[selected]) $('setting-scene').value = gallery[selected].scene;
    go('render');
  };

  function fillScenes(scenes) {
    $('setting-scene').replaceChildren();
    for (const name of scenes) {
      const opt = document.createElement('option');
      opt.value = name;
      opt.textContent = gallery.find(item => item.scene === name)?.title || friendly(name);
      $('setting-scene').append(opt);
    }
    if (gallery[selected] && scenes.includes(gallery[selected].scene))
      $('setting-scene').value = gallery[selected].scene;
  }
  function offline(text) {
    $('submit-job').disabled = true;
    $('job-state').textContent = 'Gallery only';
    $('placeholder-text').textContent = text;
    fillScenes(gallery.map(item => item.scene));
  }
  if (location.protocol === 'file:')
    offline(
        'Open Run_Transport_Lab.cmd on Windows, or run python3 viewer.py on macOS or Linux, to render a new image.');
  else {
    fetch('api/setup')
        .then(r => {
          if (!r.ok) throw new Error();
          return r.json();
        })
        .then(data => {
          setup = data;
          $('denoise-option').hidden = !data.denoiser;
          fillScenes(data.scenes);
          $('setting-threads').value = data.threads;
          poll();
        })
        .catch(() => offline('Start the local viewer with python viewer.py to render here.'));
  }
  function displayResult(viewKey) {
    if (!resultFiles) return;
    $('result-image').src = resultFiles[viewKey];
    $('result-image').alt =
        viewKey === 'route' ? 'Routing diagnostic for the rendered scene' : 'Rendered scene';
    $('result-legend').hidden = viewKey !== 'route';
    inspectable($('result-image'), $('result-inspector'), viewKey === 'route' ? resultStats : null);
    for (const button of $('result-tabs').children)
      button.setAttribute('aria-pressed', String(button.dataset.key === viewKey));
  }
  function finish(data) {
    if (lastCompleted === data.folder) return;
    lastCompleted = data.folder;
    resultFiles = data.files;
    resultStats = null;
    if (resultFiles.metrics)
      fetch(resultFiles.metrics)
          .then(response => response.json())
          .then(stats => {
            if (lastCompleted !== data.folder) return;
            resultStats = stats;
            if (!$('result-legend').hidden) inspectable($('result-image'), $('result-inspector'), stats);
            if (Number.isFinite(stats.mean_spp)) {
              const info = stats.min_spp === stats.max_spp
                  ? `${stats.min_spp} spp`
                  : `${stats.mean_spp.toFixed(1)} mean spp (${stats.min_spp}–${stats.max_spp} per pixel)`;
              $('job-message').textContent = `${modes[data.settings.mode]} · ${stats.width} × ${
                                                 stats.height} · ${info} · ${stats.seconds.toFixed(2)} s` +
                  (data.warning ? '\n' + data.warning : '');
            }
          })
          .catch(() => {});
    $('result-area').hidden = false;
    $('render-placeholder').hidden = true;
    $('result-tabs').replaceChildren();
    $('download-links').replaceChildren();
    for (const [key, title] of [
             ['beauty', 'Raw beauty'], ['denoised', 'Denoised beauty'], ['route', 'Routing map']])
      if (resultFiles[key]) {
        const button = newButton(title, () => displayResult(key));
        button.dataset.key = key;
        $('result-tabs').append(button);
      }
    for (const [key, title] of [
             ['beauty', 'Raw PNG'], ['denoised', 'Denoised PNG'], ['route', 'Routing PNG'],
             ['linear', 'Linear RGB (PFM)'], ['metrics', 'Render statistics (JSON)']])
      if (resultFiles[key]) {
        const a = document.createElement('a');
        a.href = resultFiles[key];
        a.download = '';
        a.textContent = title;
        $('download-links').append(a);
      }
    $('save-location').textContent = `Saved in ${data.folder}/`;
    displayResult(resultFiles.denoised ? 'denoised' : 'beauty');
  }
  function showState(data) {
    state = data.state;
    const busy = ['building', 'running', 'denoising'].includes(state);
    $('cancel-job').hidden = !busy;
    $('cancel-job').disabled = !!data.cancel;
    $('submit-job').disabled = busy || !setup;
    $('job-progress').hidden = !busy;
    const labels = {
      building: 'Preparing renderer',
      running: 'Rendering',
      denoising: 'Denoising',
      done: 'Complete',
      cancelled: 'Cancelled',
      error: 'Render failed',
      idle: 'Ready'
    };
    $('job-state').textContent = data.cancel && busy ? 'Cancelling' : labels[state] || '';
    const caption = $('job-message');
    if (state === 'building') {
      $('progress').removeAttribute('value');
      $('progress-text').textContent = 'Preparing scene and renderer…';
      caption.textContent = '';
    }
    if (state === 'running') {
      const elapsed = Math.max(Number(data.elapsed) || 0, Date.now() / 1000 - data.started);
      $('progress').value = data.spp || 0;
      $('progress').max = data.target || 1;
      $('progress-text').textContent = `${data.spp || 0} / ${data.target} passes · ${elapsed.toFixed(1)} s`;
      caption.textContent = '';
    }
    if (state === 'denoising') {
      $('progress').removeAttribute('value');
      $('progress-text').textContent = 'Denoising linear RGB with Intel OIDN…';
    }
    if (state === 'done') {
      const s = data.settings;
      caption.textContent = `${modes[s.mode]} · ${s.width} × ${s.height} · ${data.spp || s.spp} spp · ${
          (data.elapsed || 0).toFixed(2)} s`;
      if (data.warning) caption.textContent += "\n" + data.warning;
      finish(data);
    }
    if (state === 'error') caption.textContent = data.message || 'The renderer could not complete the run.';
    if (state === 'cancelled') caption.textContent = 'Render cancelled.';
    const preview = (state === 'running' || state === 'denoising') && data.preview;
    $('live-preview').hidden = !preview;
    if (preview) {
      const url = data.preview + '?pass=' + data.preview_pass;
      if ($('live-image').getAttribute('src') !== url) $('live-image').src = url;
    }
    if (busy) {
      $('result-area').hidden = true;
      $('render-placeholder').hidden = !!preview;
      $('placeholder-text').textContent = 'Preparing the first render pass…';
    } else if (['error', 'cancelled'].includes(state)) {
      $('render-placeholder').hidden = !!resultFiles;
      $('result-area').hidden = !resultFiles;
      $('placeholder-text').textContent = 'Choose a scene and start a render.';
    }
  }
  async function poll() {
    clearTimeout(timer);
    try {
      const response = await fetch('api/status');
      if (!response.ok) throw new Error('Could not read render progress.');
      showState(await response.json());
      if (['building', 'running', 'denoising'].includes(state)) timer = setTimeout(poll, 350);
    } catch (error) {
      $('job-message').textContent = 'The local renderer connection was interrupted.';
    }
  }
  async function post(action, data = {}) {
    const r = await fetch('api/' + action, {
      method: 'POST',
      headers: {'Content-Type': 'application/json', 'X-Transport-Token': setup.token},
      body: JSON.stringify(data)
    });
    if (!r.ok) {
      const message = await r.json();
      throw new Error(message.error || 'Render request failed.');
    }
  }
  $('settings-form').onsubmit = async event => {
    event.preventDefault();
    if (!setup || $('submit-job').disabled) return;
    const [width, height] = $('setting-size').value.split('x').map(Number);
    const data = {
      scene: $('setting-scene').value,
      mode: $('setting-mode').value,
      width,
      height,
      denoise: $('setting-denoise').checked
    };
    for (const key of ['spp', 'depth', 'threads', 'seed', 'seconds'])
      data[key] = Number($('setting-' + key).value);
    $('submit-job').disabled = true;
    try {
      await post('render', data);
      await poll();
    } catch (err) {
      $('submit-job').disabled = false;
      $('job-message').textContent = err.message;
    }
  };
  $('cancel-job').onclick = async () => {
    try {
      await post('cancel');
      await poll();
    } catch (err) {
      $('job-message').textContent = err.message;
    }
  };
})();
