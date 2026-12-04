const state = { runId: null, bundle: null, pollTimer: null };
const $ = (selector) => document.querySelector(selector);
const esc = (value) => String(value ?? '—');
const API_PREFIX = document.body.dataset.apiPrefix || '/api';

async function getJson(url) {
  const response = await fetch(url, { cache: 'no-store' });
  if (!response.ok) throw new Error(`Request failed (${response.status})`);
  return response.json();
}

function layerStatus(bundle, layer) {
  const events = bundle.event_history.events.filter((item) => item.layer === layer);
  return events.at(-1)?.status || 'NOT REACHED';
}

function renderLayers(bundle) {
  const names = [
    'Input and mission processing',
    'Constraint validation',
    'Adaptation and trajectory generation',
    'Canonical telemetry and execution adapter',
    'Advisory health assessment',
  ];
  $('#layer-cards').replaceChildren(...names.map((name, index) => {
    const card = document.createElement('article');
    card.className = 'layer-card';
    const title = document.createElement('h3');
    title.textContent = `LAYER ${index + 1} · ${name}`;
    const status = document.createElement('strong');
    status.className = 'status';
    status.dataset.state = layerStatus(bundle, index + 1);
    status.textContent = status.dataset.state;
    const updated = document.createElement('small');
    const event = bundle.event_history.events.findLast((item) => item.layer === index + 1);
    updated.textContent = event ? event.timestamp_utc : 'No event';
    card.append(title, status, updated);
    return card;
  }));
}

function renderTelemetry(bundle) {
  const snapshot = bundle.telemetry_snapshot;
  const identity = snapshot.planning_state?.source || {};
  $('#telemetry-provenance').textContent =
    `${snapshot.source.kind} · ${snapshot.source.transport} · ${snapshot.canonical_schema} · ` +
    `system ${identity.system_id ?? 'n/a'}/component ${identity.component_id ?? 'n/a'}`;
  const fields = snapshot.fields || {};
  const rows = Object.entries(fields).map(([name, item]) => {
    const row = document.createElement('tr');
    const provenance = item.provenance || {};
    for (const value of [
      name,
      item.value ?? 'UNAVAILABLE',
      item.unit,
      item.status,
      item.observed_at_epoch_ms ? new Date(item.observed_at_epoch_ms).toISOString() : '—',
      item.source_id,
      [provenance.protocol, provenance.message, provenance.field].filter(Boolean).join(' / ')
        || JSON.stringify(provenance),
    ]) {
      const cell = document.createElement('td');
      cell.textContent = esc(value);
      if (value === 'STALE' || value === 'UNAVAILABLE' || value === 'INVALID') {
        cell.className = 'status';
        cell.dataset.state = value;
      }
      row.appendChild(cell);
    }
    return row;
  });
  $('#telemetry-rows').replaceChildren(...rows);
}

function renderHealth(bundle) {
  const health = bundle.health_assessment.assessment || {};
  const faults = Array.isArray(health.faults) ? health.faults : [];
  const allocation = bundle.health_assessment.allocation_recommendation || {};
  $('#health-state').textContent = health.state || 'UNKNOWN';
  $('#health-state').className = 'status';
  $('#health-state').dataset.state = health.state || 'UNKNOWN';
  $('#recovery-state').textContent =
    `Evidence complete: ${health.evidence_complete === true ? 'YES' : health.evidence_complete === false ? 'NO' : 'UNKNOWN'} · ` +
    `classified: ${health.evidence_classified === true ? 'YES' : health.evidence_classified === false ? 'NO' : 'UNKNOWN'} · ` +
    `recovery established: ${health.recovery_established === true ? 'YES' : 'NO'}`;
  $('#health-evidence-quality').textContent =
    `Evidence quality: ${health.evidence_complete === true ? 'complete' : 'incomplete or unknown'}; ` +
    `${health.evidence_classified === true ? 'classified' : 'classification incomplete or unknown'}.`;
  $('#health-fault-summary').textContent = faults.length
    ? `Faults: ${faults.map((fault) => `${fault.category || 'UNKNOWN'} · ${fault.severity || 'UNKNOWN'} · ${fault.status || 'UNKNOWN'}`).join('; ')}`
    : 'Faults: none reported by Layer 5.';
  $('#health-recommendation').textContent =
    `Advisory recommendation: ${health.recovery_decision || allocation.reason || 'not emitted'}; ` +
    `allocation advisory ${allocation.status || 'UNKNOWN'} (non-executable).`;
  $('#health-limitations').textContent =
    `Limitations: ${(bundle.summary.evidence_limitations || []).join(' ') || 'No limitations were emitted.'}`;
  $('#health-rows').replaceChildren(...(health.signals || []).map((signal) => {
    const row = document.createElement('tr');
    for (const value of [
      signal.signal_id,
      signal.value ?? 'UNAVAILABLE',
      signal.status,
      signal.criticality,
      signal.required ? 'Yes' : 'No',
    ]) {
      const cell = document.createElement('td');
      cell.textContent = esc(value);
      row.appendChild(cell);
    }
    return row;
  }));
  $('#health-detail').textContent = JSON.stringify({
    faults,
    unresolved_conditions: health.unresolved_conditions || [],
    allocation_recommendation: allocation,
    evidence_limitations: bundle.summary.evidence_limitations || [],
  }, null, 2);
}

function renderTrajectory(bundle) {
  const layer3 = bundle.scenario_outputs?.normal_processing?.layer3 || {};
  const points = Array.isArray(layer3.trajectory_points) ? layer3.trajectory_points : [];
  const status = layer3.status || 'NOT_EMITTED';
  $('#trajectory-status').textContent =
    `${status} · TCS ${layer3.tcs_contract_version || 'UNKNOWN'} · ${points.length} points`;
  $('#trajectory-status').dataset.state = status;
  $('#trajectory-source-note').textContent = points.length
    ? 'Waypoint sequence from the selected run’s actual production Layer 3 output; altitude reference and timing are preserved.'
    : 'No trajectory points were emitted; no waypoints are inferred.';
  $('#trajectory-rows').replaceChildren(...points.map((point, index) => {
    const position = point.position || {};
    const velocity = point.velocity || {};
    const row = document.createElement('tr');
    for (const value of [
      index + 1,
      position.latitude,
      position.longitude,
      point.altitude,
      point.altitude_reference,
      `N=${velocity.north ?? 'not emitted'} / E=${velocity.east ?? 'not emitted'} / D=${velocity.down ?? 'not emitted'}`,
      point.heading,
      point.time_from_start_s === undefined ? undefined : `${point.time_from_start_s} s`,
    ]) {
      const cell = document.createElement('td');
      cell.textContent = esc(value);
      row.appendChild(cell);
    }
    return row;
  }));
}

function renderTimeline(bundle) {
  const events = [...bundle.event_history.events].sort((a, b) =>
    String(a.timestamp_utc).localeCompare(String(b.timestamp_utc))
    || a.layer - b.layer);
  $('#event-count').textContent =
    `${bundle.events.total} events${bundle.events.truncated ? ' · truncated' : ''}`;
  $('#timeline').replaceChildren(...events.map((event) => {
    const item = document.createElement('li');
    for (const value of [
      event.timestamp_utc,
      `L${event.layer}`,
      `${event.scenario_id} · ${event.layer_name}`,
      event.status,
      event.duration_ms == null ? 'duration n/a' : `${Number(event.duration_ms).toFixed(3)} ms`,
    ]) {
      const cell = document.createElement(value === event.timestamp_utc ? 'time' : 'span');
      cell.textContent = esc(value);
      item.appendChild(cell);
    }
    return item;
  }));
}

function renderEvents(bundle) {
  const events = bundle.events.events;
  $('#event-rows').replaceChildren(...events.map((event) => {
    const row = document.createElement('tr');
    for (const value of [
      event.timestamp_utc,
      `L${event.layer} · ${event.layer_name}`,
      event.scenario_id,
      event.status,
      event.operation,
      event.duration_ms == null ? '—' : `${Number(event.duration_ms).toFixed(3)} ms`,
      event.reason_code || '',
    ]) {
      const cell = document.createElement('td');
      cell.textContent = esc(value);
      row.appendChild(cell);
    }
    return row;
  }));
  $('#history-notice').textContent = bundle.events.truncated
    ? `Showing ${events.length} of ${bundle.events.total}; older records are not included in this response.`
    : `${bundle.events.total} matching events; event store is bounded to 500 records per run.`;
  $('#truncation-state').textContent = bundle.events.truncated ? 'TRUNCATED' : 'COMPLETE';
}

function renderScenarios(bundle) {
  const scenarios = bundle.summary.scenarios || [];
  $('#scenario-cards').replaceChildren(...scenarios.map((scenario) => {
    const card = document.createElement('article');
    card.className = 'scenario-card';
    const heading = document.createElement('h3');
    heading.textContent = scenario.scenario;
    const body = document.createElement('p');
    body.textContent = `L1 ${scenario.layer1} · L2 ${scenario.layer2} · L3 ${scenario.layer3} · L4 ${scenario.layer4} · L5 ${scenario.layer5}`;
    card.append(heading, body);
    return card;
  }));
}

function renderDetails(bundle) {
  const outputs = bundle.scenario_outputs;
  $('#engineering-details').replaceChildren(...Object.entries(outputs).map(([name, output]) => {
    const details = document.createElement('details');
    const summary = document.createElement('summary');
    summary.textContent = name;
    const pre = document.createElement('pre');
    pre.textContent = JSON.stringify(output, null, 2);
    details.append(summary, pre);
    return details;
  }));
}

function render(bundle) {
  state.bundle = bundle;
  state.runId = bundle.run_id;
  $('#run-status').textContent = `Loaded ${bundle.run_id}`;
  $('#run-result').textContent = `${bundle.summary.result} · ${bundle.summary.transport}`;
  $('#run-id').textContent = bundle.run_id;
  $('#run-command').textContent = bundle.summary.command || 'UNKNOWN';
  $('#run-scenarios').textContent = (bundle.summary.scenarios || [])
    .map((scenario) => scenario.scenario)
    .join(' · ') || 'Not emitted';
  const startedAt = bundle.summary.started_at_utc;
  $('#run-started-at').textContent = startedAt || 'Timestamp unavailable';
  $('#run-started-at').dateTime = startedAt || '';
  renderLayers(bundle);
  renderTelemetry(bundle);
  renderHealth(bundle);
  renderTrajectory(bundle);
  renderTimeline(bundle);
  renderEvents(bundle);
  renderScenarios(bundle);
  renderDetails(bundle);
}

async function refresh() {
  const filters = new URLSearchParams();
  for (const [key, selector] of [
    ['q', '#filter-query'], ['layer', '#filter-layer'], ['status', '#filter-status'],
    ['since', '#filter-since'], ['until', '#filter-until'],
  ]) {
    const value = $(selector).value;
    if (value) filters.set(key, value);
  }
  if ($('#filter-errors').checked) filters.set('errors', '1');
  try {
    const bundle = await getJson(`${API_PREFIX}/runs/${encodeURIComponent(state.runId || 'latest')}?${filters}`);
    render(bundle);
  } catch (error) {
    $('#run-status').textContent = error.message;
  }
}

async function refreshTelemetry() {
  try {
    const telemetry = await getJson(`${API_PREFIX}/telemetry`);
    const status = telemetry.connection_state || 'UNKNOWN';
    $('#telemetry-state').textContent = `${telemetry.source.toUpperCase()} · ${status}`;
    $('#telemetry-state').dataset.state = status;
  } catch {
    $('#telemetry-state').textContent = 'ERROR';
    $('#telemetry-state').dataset.state = 'ERROR';
  }
}

async function initialize() {
  try {
    const [health, runs] = await Promise.all([
      getJson(`${API_PREFIX}/health`),
      getJson(`${API_PREFIX}/runs`),
    ]);
    if (health.external_connections !== false) throw new Error('Backend is not offline-only');
    $('#run-select').replaceChildren(...runs.runs.map((runId) => {
      const option = document.createElement('option');
      option.value = runId;
      option.textContent = runId;
      return option;
    }));
    state.runId = runs.runs[0] || 'latest';
    await refresh();
    await refreshTelemetry();
    state.pollTimer = window.setInterval(refreshTelemetry, 3000);
  } catch (error) {
    $('#run-status').textContent = `Dashboard unavailable: ${error.message}`;
  }
}

$('#refresh-button').addEventListener('click', refresh);
$('#run-select').addEventListener('change', (event) => {
  state.runId = event.target.value;
  refresh();
});
for (const selector of ['#filter-query', '#filter-layer', '#filter-status', '#filter-since', '#filter-until', '#filter-errors']) {
  $(selector).addEventListener('change', refresh);
}
$('#filter-query').addEventListener('input', () => {
  window.clearTimeout(state.searchTimer);
  state.searchTimer = window.setTimeout(refresh, 200);
});
$('#export-json').addEventListener('click', () => {
  window.location.href = `${API_PREFIX}/export/json?run_id=${encodeURIComponent(state.runId)}`;
});
$('#export-markdown').addEventListener('click', () => {
  window.location.href = `${API_PREFIX}/export/markdown?run_id=${encodeURIComponent(state.runId)}`;
});
initialize();
