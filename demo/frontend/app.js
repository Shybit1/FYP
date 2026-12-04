const state = { result: null, artifact: 'cfr', history: [] };
const input = document.querySelector('#command-input');
const form = document.querySelector('#command-form');
const presets = document.querySelector('#presets');
const artifactView = document.querySelector('#artifact-view');
const adapterMode = document.querySelector('#adapter-mode');
let executionInProgress = false;
let activeExecutionRequest = 0;
let liveExecutionAvailable = false;
let liveExecutionBlockReason = 'Checking Webots telemetry';
const statusPollOptions = window.MISSION_CONSOLE_STATUS_POLL_OPTIONS || {};
const testRequestOptions = window.MISSION_CONSOLE_TEST_REQUEST_OPTIONS || null;
const STATUS_POLL_INTERVAL_MS = Number.isFinite(statusPollOptions.interval_ms)
  ? statusPollOptions.interval_ms
  : 80;
const STATUS_POLL_MAX_ATTEMPTS = Number.isInteger(statusPollOptions.max_attempts) && statusPollOptions.max_attempts > 0
  ? statusPollOptions.max_attempts
  : 300;
const STATUS_POLL_TIMEOUT_MS = Number.isFinite(statusPollOptions.timeout_ms) && statusPollOptions.timeout_ms > 0
  ? statusPollOptions.timeout_ms
  : 30000;
const STATUS_REQUEST_TIMEOUT_MS = Number.isFinite(statusPollOptions.request_timeout_ms) && statusPollOptions.request_timeout_ms > 0
  ? statusPollOptions.request_timeout_ms
  : 5000;
const STATUS_UNKNOWN_RETRY_LIMIT = 10;
const STATUS_POLL_INITIAL_DELAY_MS = Number.isFinite(statusPollOptions.initial_delay_ms)
  ? Math.max(0, statusPollOptions.initial_delay_ms)
  : 25;
const modeLabels = {
  webots_simple: 'kinematic simulation, no flight dynamics',
  ardupilot_sitl: 'ArduPilot SITL (fail-closed adapter)',
  demo_synthetic: 'Synthetic demo state (no live telemetry)',
  offline_software: 'Offline software mission (mock Layer 4; no sockets)',
  offline_in_memory: 'Offline production path (in-memory transport; no sockets)',
  in_memory_acceptance: 'Test-only production path (in-memory transport; no sockets)',
};
const scenarioLab = document.querySelector('#scenario-lab');
const scenarioSelect = document.querySelector('#offline-scenario');
const scenarioSignal = document.querySelector('#scenario-signal');

function geographicRequestOptions() {
  const zoneText = String(document.querySelector('#geographic-zones').value ?? '').trim();
  const options = {};
  if (zoneText) {
    let zones;
    try {
      zones = JSON.parse(zoneText);
    } catch (error) {
      throw new Error(`Geographic zones must be valid JSON: ${error.message}`);
    }
    if (!Array.isArray(zones) || zones.some((zone) => !zone || typeof zone !== 'object' || Array.isArray(zone))) {
      throw new Error('Geographic zones must be a JSON array of zone objects');
    }
    options.geographic_no_fly_zones = zones;
  }

  const name = String(document.querySelector('#target-name').value ?? '').trim();
  const latitudeText = String(document.querySelector('#target-latitude').value ?? '').trim();
  const longitudeText = String(document.querySelector('#target-longitude').value ?? '').trim();
  const altitudeText = String(document.querySelector('#target-altitude').value ?? '').trim();
  const altitudeReference = String(document.querySelector('#target-altitude-reference').value ?? '');
  const targetFields = [latitudeText, longitudeText, altitudeText, altitudeReference];
  if (targetFields.some(Boolean)) {
    if (!name || targetFields.some((value) => !value)) {
      throw new Error('Provide waypoint name, latitude, longitude, altitude, and altitude reference together');
    }
    const latitude = Number(latitudeText);
    const longitude = Number(longitudeText);
    const altitude = Number(altitudeText);
    if (!Number.isFinite(latitude) || latitude < -90 || latitude > 90 ||
        !Number.isFinite(longitude) || longitude < -180 || longitude > 180 ||
        !Number.isFinite(altitude) || !['AMSL', 'AGL'].includes(altitudeReference)) {
      throw new Error('Waypoint coordinates, altitude, or altitude reference are invalid');
    }
    options.target_position = {
      name,
      latitude_deg: latitude,
      longitude_deg: longitude,
      altitude_m: altitude,
      altitude_reference: altitudeReference,
    };
  }
  return options;
}

function pretty(value) { return value ? JSON.stringify(value, null, 2) : 'No artifact emitted.'; }
function statusText(stage) {
  return typeof stage?.status === 'string' ? stage.status : 'UNKNOWN';
}
function layer5DisplayAssessment(layer5) {
  const record = objectRecord(layer5);
  const restored = objectRecord(record.restored);
  return typeof restored.status === 'string' && restored.assessment
    ? restored
    : record;
}
function layer5DisplayStatus(layer5) {
  const record = objectRecord(layer5);
  const restored = objectRecord(record.restored);
  return typeof restored.status === 'string' && restored.assessment
    ? `${restored.status} · RESTORED`
    : statusText(record);
}
function stageClass(status) { return String(status).toLowerCase().replaceAll('_', '-'); }

function renderPresets(items) {
  presets.innerHTML = '';
  (items || []).forEach((item) => {
    const button = document.createElement('button');
    button.className = 'preset';
    button.type = 'button';
    button.textContent = item.label;
    button.title = item.command;
    button.addEventListener('click', () => { input.value = item.command; input.focus(); });
    presets.appendChild(button);
  });
}

function renderStages(result) {
  const stages = {
    layer1: result.layer1,
    layer2: result.layer2,
    layer3: result.layer3,
    layer4: result.layer4,
    layer5: result.layer5_advisory,
  };
  Object.entries(stages).forEach(([key, stage]) => {
    const card = document.querySelector(`[data-stage="${key}"]`);
    const status = key === 'layer5' ? layer5DisplayStatus(stage) : statusText(stage);
    const state = key === 'layer5'
      ? statusText(layer5DisplayAssessment(stage))
      : status;
    card.className = `stage-card ${stageClass(state)}`;
    card.querySelector('.stage-status').textContent = status;
    const duration = card.querySelector('.stage-duration');
    if (duration) {
      const pythonTimings = result.latency?.python_stages || {};
      const runnerTimings = result.latency?.runner_timings?.stages || {};
      const layer3Durations = [
        runnerTimings.layer3_adaptation?.duration_ms,
        runnerTimings.layer3_generation?.duration_ms,
      ];
      const measurement = key === 'layer1'
        ? pythonTimings.layer1_normalize_and_cfr
        : key === 'layer2'
          ? runnerTimings.layer2_validation
          : key === 'layer3' && layer3Durations.every(Number.isFinite)
            ? { duration_ms: layer3Durations.reduce((total, value) => total + value, 0) }
            : key === 'layer4'
              ? runnerTimings.layer4_total
              : null;
      duration.textContent = Number.isFinite(measurement?.duration_ms)
        ? `${Number(measurement.duration_ms).toFixed(2)} ms`
        : 'Duration not emitted';
    }
  });
  document.querySelector('#execution-label').textContent = `${result.execution_id} / ${result.command}`;
  const safety = result.layer3?.geographic_safety;
  const failure = result.layer3?.failure || result.layer2?.failure;
  const safetyElement = document.querySelector('#geographic-safety-result');
  if (safety?.status === 'PASSED') {
    safetyElement.textContent = `Geographic safety: PASSED (${safety.zones_configured} configured zone(s); ${safety.altitude_reference})`;
  } else if (safety?.status === 'REJECTED' ||
             failure?.failed_stage === 'geographic_validation') {
    safetyElement.textContent = `Geographic safety: REJECTED — ${failure?.message || failure?.reason_text || 'restricted-area intersection'}`;
  } else if (result.layer3?.status === 'SUCCESS') {
    safetyElement.textContent = 'Geographic safety: NOT CONFIGURED';
  } else if (failure?.code === 'SCHEMA_FAILURE' ||
             failure?.message?.includes('target_position')) {
    safetyElement.textContent = `Geographic/altitude input rejected — ${failure.message}`;
  } else {
    safetyElement.textContent = 'Geographic safety: NOT EVALUATED';
  }
  renderFlightExecution(result);
}

function renderFlightExecution(result) {
  const flight = result.flight_execution;
  const stages = flight?.stages || {};
  const outcomeKey = ['completed', 'failed', 'unknown'].find((key) => stages[key]?.status !== 'NOT_REACHED');
  const visibleStages = {
    generated: stages.generated,
    submitted: stages.submitted,
    acknowledged: stages.acknowledged,
    executing: stages.executing,
    outcome: outcomeKey ? stages[outcomeKey] : null,
  };
  if (result.adapter_mode && modeLabels[result.adapter_mode]) adapterMode.value = result.adapter_mode;
  const label = flight?.mode_label || result.mode_label || modeLabels[adapterMode.value];
  document.querySelector('#adapter-mode-label').textContent = label;
  document.querySelector('#selected-mode-label').textContent = label;
  Object.entries(visibleStages).forEach(([key, stage]) => {
    const card = document.querySelector(`[data-flight-stage="${key}"]`);
    const status = stage?.status || 'NOT_REACHED';
    card.className = `execution-stage ${status.toLowerCase().replaceAll('_', '-')}`;
    card.querySelector('.execution-status').textContent = status.replaceAll('_', ' ');
    card.querySelector('.execution-time').textContent = stage?.timestamp_ms
      ? new Date(stage.timestamp_ms).toLocaleTimeString()
      : '--';
  });
  const reason = flight?.rejection_reason || stages.failed?.reason || stages.unknown?.reason || '';
  const reasonElement = document.querySelector('#execution-reason');
  const reasonCode = stages.failed?.code || stages.unknown?.code || stages.unknown?.status || 'REJECTION';
  reasonElement.textContent = reason ? `${reasonCode}: ${reason}` : '';
  reasonElement.hidden = !reason;
}

function renderLatency(result) {
  const latency = result.latency;
  const total = latency?.end_to_end;
  const totalElement = document.querySelector('#latency-total');
  const rows = document.querySelector('#latency-rows');
  rows.replaceChildren();
  if (!latency || !total) {
    totalElement.textContent = 'No timing record';
    rows.innerHTML = '<tr><td colspan="4">No timing record</td></tr>';
    return;
  }

  totalElement.textContent = `${Number(total.duration_ms).toFixed(2)} ms end-to-end · ${latency.execution_id}`;
  const measurements = [['end_to_end', total]];
  Object.entries(latency.python_stages || {}).forEach(([name, value]) => measurements.push([name, value]));
  Object.entries(latency.runner_timings?.stages || {}).forEach(([name, value]) => measurements.push([name, value]));
  measurements.forEach(([name, measurement]) => {
    const row = document.createElement('tr');
    const stage = document.createElement('th');
    stage.scope = 'row';
    stage.textContent = name.replaceAll('_', ' ');
    const duration = document.createElement('td');
    duration.textContent = Number.isFinite(measurement.duration_ms)
      ? `${Number(measurement.duration_ms).toFixed(3)} ms`
      : '--';
    const status = document.createElement('td');
    status.textContent = measurement.status || 'UNKNOWN';
    const category = document.createElement('td');
    category.textContent = measurement.category || measurement.clock_domain || '--';
    row.append(stage, duration, status, category);
    rows.appendChild(row);
  });
}

function renderIdentity(result) {
  const cfr = result.layer1?.cfr;
  const vmp = result.layer2?.vmp;
  const mission = result.layer3?.mission;
  const tcs = result.layer3?.tcs;
  const ids = [cfr?.command_id, vmp?.command_id, mission?.command_id, tcs?.command_id].filter(Boolean);
  const identical = ids.length > 0 && ids.every((id) => id === ids[0]);
  document.querySelector('#command-id').textContent = ids[0] || result.layer1?.failure?.code || '--';
  document.querySelector('#identity-state').textContent = identical ? 'Identity preserved across emitted artifacts' : 'Identity unavailable or mismatched';
  document.querySelector('#identity-state').style.color = identical ? 'var(--green-bright)' : 'var(--red)';
  document.querySelector('#intent').textContent = cfr?.intent || '--';
  document.querySelector('#validity').textContent = tcs ? `${tcs.valid_until_ms} ms` : vmp ? `${vmp.vmp_expires_at_ms} ms` : '--';
  const target = mission?.resolved_targets?.[0];
  document.querySelector('#target').textContent = target ? `${target.kind} / ${target.name}` : cfr?.parameters?.target ? `${cfr.parameters.target.kind} / ${cfr.parameters.target.name}` : 'None';
  const params = mission?.mission_parameters || cfr?.parameters;
  document.querySelector('#parameters').textContent = params ? Object.keys(params).join(', ') : '--';

  const constraints = document.querySelector('#constraints');
  const results = vmp?.constraint_results || [];
  const mapped = (mission?.constraints || []).map((item) => {
    const evaluation = results.find((entry) => entry.constraint_id === item.constraint_id);
    return { ...item, ...(evaluation || {}), status: evaluation?.status || 'NOT_REPORTED' };
  });
  const allConstraints = [
    ...mapped,
    ...results.filter((item) => !mapped.some((entry) => entry.constraint_id === item.constraint_id)),
  ];
  constraints.replaceChildren();
  if (!allConstraints.length) {
    const empty = document.createElement('span');
    empty.className = 'muted';
    empty.textContent = 'No constraints emitted';
    constraints.appendChild(empty);
    return;
  }
  allConstraints.forEach((item) => {
    const row = document.createElement('div');
    row.className = 'constraint-item';
    const description = document.createElement('span');
    description.textContent = item.kind || item.constraint_id || 'Constraint';
    const status = document.createElement('strong');
    status.textContent = item.status || 'UNKNOWN';
    status.className = item.status === 'PASS'
      ? 'pass'
      : item.status === 'FAIL' || item.status === 'VIOLATED'
        ? 'fail'
        : 'unknown';
    row.append(description, status);
    const actual = document.createElement('small');
    actual.textContent = `Actual: ${item.actual_value ?? 'not emitted'} · Limit: ${item.limit_value ?? 'not emitted'} · Margin: ${item.margin ?? 'not emitted'}`;
    row.appendChild(actual);
    constraints.appendChild(row);
  });
}

function displayValue(value, missing = 'Not emitted') {
  if (value === undefined) return missing;
  if (value === null) return 'null';
  return typeof value === 'string' ? value : JSON.stringify(value);
}

function objectRecord(value) {
  return value && typeof value === 'object' && !Array.isArray(value) ? value : {};
}

function appendTableRow(body, values) {
  const row = document.createElement('tr');
  values.forEach((value) => {
    const cell = document.createElement('td');
    cell.textContent = displayValue(value);
    row.appendChild(cell);
  });
  body.appendChild(row);
}

function formatTimestamp(value) {
  return Number.isFinite(value) ? new Date(value).toISOString() : 'Not emitted';
}

function renderLayer4(result) {
  const layer4 = objectRecord(result.layer4);
  const adapter = objectRecord(layer4.adapter);
  const transport = objectRecord(layer4.transport);
  const canonical = objectRecord(layer4.canonical_state);
  const lifecycle = objectRecord(layer4.adapter_lifecycle);
  const flight = objectRecord(lifecycle.mission_execution);
  const layer4InputQuality = objectRecord(
    objectRecord(result.acceptance_evidence).layer4_input_quality,
  );
  const statusElement = document.querySelector('#layer4-status');
  statusElement.textContent = typeof layer4.status === 'string' ? layer4.status : 'UNKNOWN';
  statusElement.dataset.state = statusElement.textContent;
  document.querySelector('#layer4-source-note').textContent =
    layer4InputQuality.signal_id
      ? `Controlled Layer 4 input: ${layer4InputQuality.signal_id} ${layer4InputQuality.quality}; ` +
        `canonical state produced=${layer4InputQuality.canonical_state_produced ?? 'unknown'}, ` +
        `field emitted=${layer4InputQuality.canonical_field_emitted ?? 'unknown'}, ` +
        `rejected at=${layer4InputQuality.rejection_stage || 'not rejected'}.`
      : layer4.telemetry?.reason || layer4.canonical_state?.reason || '';
  document.querySelector('#layer4-adapter').textContent =
    `${adapter.implementation || 'UNKNOWN'} (${adapter.mode || 'mode not emitted'}) · ${adapter.mode_label || 'label not emitted'}`;
  document.querySelector('#layer4-transport').textContent =
    `${transport.kind || 'UNKNOWN'} · ${transport.status || 'UNKNOWN'}`;
  document.querySelector('#layer4-transport-config').textContent =
    transport.configuration || 'Configuration details not emitted';
  document.querySelector('#canonical-state-status').textContent = canonical.status || 'UNKNOWN';
  document.querySelector('#canonical-state-contract').textContent = canonical.contract || 'UNKNOWN';
  document.querySelector('#canonical-state-document').textContent = canonical.document
    ? JSON.stringify(canonical.document, null, 2)
    : canonical.reason || 'No canonical state emitted.';
  document.querySelector('#layer4-diagnostics').textContent = JSON.stringify({
    layer4_status: layer4.status || 'UNKNOWN',
    execution: flight,
    errors: flight.rejection_reason || flight.stages?.failed?.reason || null,
    adapter_connect: lifecycle.connection || null,
    adapter_prepare: lifecycle.preparation || null,
    adapter_submission: lifecycle.submission || null,
  }, null, 2);

  const lifecycleRows = document.querySelector('#layer4-lifecycle-rows');
  lifecycleRows.replaceChildren();
  const timings = [
    ['Adapter connection', lifecycle.connection],
    ['Mission preparation', lifecycle.preparation],
    ['Mission submission', lifecycle.submission],
  ];
  timings.forEach(([name, value]) => {
    const item = value || {};
    appendTableRow(lifecycleRows, [
      name,
      item.status || 'UNKNOWN',
      Number.isFinite(item.duration_ms) ? `${Number(item.duration_ms).toFixed(3)} ms` : 'Not emitted',
      item.reason || 'No reason emitted',
    ]);
  });
  const flightStages = objectRecord(flight.stages);
  ['generated', 'submitted', 'acknowledged', 'executing', 'completed', 'failed', 'unknown']
    .forEach((name) => {
      const item = flightStages[name] || { status: 'NOT_REPORTED' };
      appendTableRow(lifecycleRows, [
        `Mission ${name}`,
        item.status || 'UNKNOWN',
        formatTimestamp(item.timestamp_ms),
        item.reason || item.code || '',
      ]);
    });
  const tcs = objectRecord(result.layer3).tcs;
  const missionId = flight.execution_id || result.latency?.adapter_execution_id;
  document.querySelector('#layer4-mission-items').textContent =
    Array.isArray(tcs?.points) ? String(tcs.points.length) : 'Not emitted';
  document.querySelector('#layer4-home-reference').textContent =
    'UNKNOWN · no home-reference field is emitted by this console execution path';
  document.querySelector('#layer4-lifecycle-note').textContent =
    `Adapter execution identity: ${missionId || 'not emitted'} · ` +
    `Read-back: ${lifecycle.readback?.status || 'UNKNOWN'} · Verification: ${lifecycle.verification?.status || 'UNKNOWN'}. ` +
    `${lifecycle.readback?.reason || ''}`;

  const telemetryRows = document.querySelector('#layer4-telemetry-rows');
  telemetryRows.replaceChildren();
  const telemetry = objectRecord(layer4.telemetry);
  Object.entries(objectRecord(telemetry.fields)).forEach(([name, rawField]) => {
    const field = objectRecord(rawField);
    appendTableRow(telemetryRows, [
      name,
      field.value,
      field.validity || 'UNKNOWN',
      field.status || field.availability || 'UNKNOWN',
      `age=${field.age_ms ?? 'unknown'} ms; limit=${field.freshness_limit_ms ?? 'unknown'} ms`,
      field.source_id || field.source || 'Not emitted',
      field.provenance || 'Not emitted',
    ]);
  });
  document.querySelector('#layer4-telemetry-note').textContent =
    telemetry.status === 'AVAILABLE'
      ? 'Values are the canonical evidence passed by the backend; absent quality attributes remain UNKNOWN.'
      : telemetry.reason || 'Telemetry evidence unavailable; no values are inferred.';
}

function renderLayer5(result) {
  const layer5 = objectRecord(result.layer5_advisory);
  const recoverySequence = ['healthy', 'degraded', 'continued_degraded', 'restored']
    .every((step) => objectRecord(layer5[step]).assessment);
  const assessmentOutput = layer5DisplayAssessment(layer5);
  const assessment = objectRecord(assessmentOutput.assessment);
  const statusElement = document.querySelector('#layer5-status');
  statusElement.textContent = layer5DisplayStatus(layer5);
  statusElement.dataset.state = statusText(assessmentOutput);
  const history = objectRecord(assessmentOutput.monitor_history);
  const events = Array.isArray(history.events)
    ? history.events.filter((event) => event && typeof event === 'object' && !Array.isArray(event))
    : [];
  const assessmentEvent = [...events].reverse().find((event) => event.type === 'ASSESSMENT');
  document.querySelector('#layer5-state').textContent = assessment.state || 'UNKNOWN';
  document.querySelector('#layer5-correlation').textContent =
    `${result.run_id || 'run unknown'} / ${result.scenario_id || 'scenario unknown'} / ${result.correlation_id || 'correlation unknown'}`;
  document.querySelector('#layer5-timestamp').textContent =
    formatTimestamp(assessmentEvent?.timestamp_ms);
  document.querySelector('#layer5-evidence-complete').textContent =
    assessment.evidence_complete === undefined ? 'UNKNOWN' : String(assessment.evidence_complete);
  document.querySelector('#layer5-evidence-classified').textContent =
    assessment.evidence_classified === undefined ? 'UNKNOWN' : String(assessment.evidence_classified);
  document.querySelector('#layer5-recovery-eligibility').textContent =
    'UNKNOWN · runtime does not emit separate eligibility';
  document.querySelector('#layer5-recovery').textContent =
    assessment.recovery_established === undefined ? 'UNKNOWN' : String(assessment.recovery_established);
  document.querySelector('#layer5-recovery-decision').textContent =
    assessment.recovery_decision || 'Not emitted';
  document.querySelector('#layer5-assessment-sequence').textContent =
    recoverySequence
      ? 'Recovery sequence: healthy → degraded → continued degraded → restored'
      : layer5.history?.latest_sequence === undefined
        ? 'Not emitted'
        : String(layer5.history.latest_sequence);
  const unresolved = Array.isArray(assessment.unresolved_conditions)
    ? assessment.unresolved_conditions
    : [];
  document.querySelector('#layer5-reason').textContent =
    (recoverySequence
      ? 'Showing the restored assessment; all four actual runtime assessments remain in the complete output.'
      : assessmentOutput.reason || layer5.reason)
    || unresolved.map(displayValue).join('; ')
    || '';

  const signalRows = document.querySelector('#layer5-signal-rows');
  signalRows.replaceChildren();
  (Array.isArray(assessment.signals) ? assessment.signals : [])
    .filter((signal) => signal && typeof signal === 'object' && !Array.isArray(signal))
    .forEach((signal) => {
    const age = Number.isFinite(signal.observed_at_ms) && Number.isFinite(assessmentEvent?.timestamp_ms)
      && signal.observed_at_ms > 0
      ? Math.max(0, assessmentEvent.timestamp_ms - signal.observed_at_ms)
      : null;
    appendTableRow(signalRows, [
      signal.signal_id,
      signal.value,
      signal.status || 'UNKNOWN',
      signal.validity || 'UNKNOWN',
      signal.availability || 'UNKNOWN',
      signal.required === undefined ? 'UNKNOWN' : signal.required ? 'Yes' : 'No',
      signal.criticality || 'UNKNOWN',
      `age=${age === null ? 'unknown' : age} ms; limit=${signal.freshness_limit_ms ?? 'unknown'} ms`,
      [signal.reason, signal.provenance].filter(Boolean).join(' · ') || 'No reason or provenance emitted',
    ]);
  });
  document.querySelector('#layer5-signal-note').textContent =
    Array.isArray(assessment.signals)
      ? `${assessment.signals.length} signal records emitted by the production runtime.`
      : 'Signal records were not emitted; absence is not evidence of healthy state.';

  const faults = Array.isArray(assessment.faults)
    ? assessment.faults.filter((fault) => fault && typeof fault === 'object' && !Array.isArray(fault))
    : [];
  const faultRows = document.querySelector('#layer5-fault-rows');
  faultRows.replaceChildren();
  faults.forEach((fault) => appendTableRow(faultRows, [
    fault.fault_id,
    fault.category,
    fault.severity,
    fault.component,
    formatTimestamp(fault.detected_at_ms),
    fault.status,
    fault.description,
    fault.provenance || 'Not emitted by runtime',
  ]));
  document.querySelector('#layer5-fault-note').textContent =
    Array.isArray(assessment.faults)
      ? `${faults.length} runtime-reported fault records.`
      : 'Fault records were not emitted; absence is not evidence of healthy state.';
  document.querySelector('#layer5-allocation').textContent =
    assessmentOutput.allocation_recommendation
      ? JSON.stringify(assessmentOutput.allocation_recommendation, null, 2)
      : 'Allocation assessment not emitted; no recommendation is inferred.';

  const historyRows = document.querySelector('#layer5-history-rows');
  historyRows.replaceChildren();
  events.forEach((event) => appendTableRow(historyRows, [
    formatTimestamp(event.timestamp_ms),
    event.type,
    event.detail,
  ]));
  const historyMetadata = objectRecord(layer5.history);
  document.querySelector('#layer5-history-state').textContent =
    history.history_available === false
      ? 'Runtime reports history unavailable.'
      : `Storage=${historyMetadata.storage || 'unknown'}; durable=${historyMetadata.durable_persistence === false ? 'no' : 'unknown'}; ` +
        `retained=${history.retained_records ?? 'unknown'}; dropped=${history.dropped_records ?? 'unknown'}; ` +
        `truncated=${history.truncated === undefined ? 'unknown' : history.truncated}. ` +
        'Only runtime-reported bounded in-process history is shown.';
  document.querySelector('#layer5-diagnostics').textContent =
    layer5.status ? JSON.stringify(layer5, null, 2) : 'No Layer 5 advisory output emitted.';
}

function renderTrajectory(tcs) {
  const body = document.querySelector('#trajectory-rows');
  body.replaceChildren();
  (Array.isArray(tcs?.points) ? tcs.points : [])
    .filter((point) => point && typeof point === 'object' && !Array.isArray(point))
    .forEach((point, index) => {
    const position = objectRecord(point.position);
    const velocity = objectRecord(point.velocity);
    appendTableRow(body, [
      index + 1,
      position.latitude,
      position.longitude,
      point.altitude,
      point.altitude_reference,
      `N=${velocity.north ?? 'not emitted'} / E=${velocity.east ?? 'not emitted'} / D=${velocity.down ?? 'not emitted'}`,
      point.heading,
      point.time_from_start_s === undefined ? undefined : `${point.time_from_start_s} s`,
    ]);
  });
}

function renderMap(tcs) {
  const svg = document.querySelector('#trajectory-map');
  const empty = document.querySelector('#map-empty');
  svg.innerHTML = '';
  if (!tcs?.points?.length) { empty.style.display = 'flex'; document.querySelector('#point-count').textContent = '0 points'; return; }
  empty.style.display = 'none';
  const points = tcs.points;
  document.querySelector('#point-count').textContent = `${points.length} points`;
  for (let x = 20; x <= 680; x += 55) { const line = document.createElementNS('http://www.w3.org/2000/svg', 'line'); line.setAttribute('x1', x); line.setAttribute('x2', x); line.setAttribute('y1', 0); line.setAttribute('y2', 410); line.setAttribute('class', 'map-grid'); svg.appendChild(line); }
  for (let y = 20; y <= 390; y += 55) { const line = document.createElementNS('http://www.w3.org/2000/svg', 'line'); line.setAttribute('x1', 0); line.setAttribute('x2', 700); line.setAttribute('y1', y); line.setAttribute('y2', y); line.setAttribute('class', 'map-grid'); svg.appendChild(line); }
  const lats = points.map((p) => p.position.latitude); const lons = points.map((p) => p.position.longitude);
  const minLat = Math.min(...lats), maxLat = Math.max(...lats), minLon = Math.min(...lons), maxLon = Math.max(...lons);
  const latSpan = Math.max(maxLat - minLat, 0.00001), lonSpan = Math.max(maxLon - minLon, 0.00001);
  const projected = points.map((p) => ({ x: 50 + ((p.position.longitude - minLon) / lonSpan) * 600, y: 360 - ((p.position.latitude - minLat) / latSpan) * 300 }));
  const path = document.createElementNS('http://www.w3.org/2000/svg', 'polyline'); path.setAttribute('points', projected.map((p) => `${p.x},${p.y}`).join(' ')); path.setAttribute('class', 'trajectory-line'); svg.appendChild(path);
  projected.forEach((p, index) => { const circle = document.createElementNS('http://www.w3.org/2000/svg', 'circle'); circle.setAttribute('cx', p.x); circle.setAttribute('cy', p.y); circle.setAttribute('r', index === 0 || index === projected.length - 1 ? 6 : 3); circle.setAttribute('class', `trajectory-point ${index === 0 ? 'start' : index === projected.length - 1 ? 'end' : ''}`); circle.setAttribute('aria-label', `TCS point ${index + 1}`); svg.appendChild(circle); });
}

function renderAltitudeProfile(tcs) {
  const svg = document.querySelector('#altitude-chart');
  const empty = document.querySelector('#chart-empty');
  const range = document.querySelector('#altitude-range');
  svg.innerHTML = '';
  if (!tcs?.points?.length) {
    empty.style.display = 'flex';
    range.textContent = '0 m';
    return;
  }
  empty.style.display = 'none';

  const points = tcs.points.filter((point) => Number.isFinite(point.altitude) && Number.isFinite(point.time_from_start_s));
  if (!points.length) {
    empty.style.display = 'flex';
    range.textContent = '0 m';
    return;
  }

  const times = points.map((point) => Number(point.time_from_start_s));
  const altitudes = points.map((point) => Number(point.altitude));
  const minTime = Math.min(...times);
  const maxTime = Math.max(...times);
  const minAltitude = Math.min(...altitudes);
  const maxAltitude = Math.max(...altitudes);
  const timeSpan = Math.max(maxTime - minTime, 1);
  const altitudeSpan = Math.max(maxAltitude - minAltitude, 1);

  const width = 700;
  const height = 200;
  const padding = { top: 16, right: 18, bottom: 30, left: 42 };
  const innerWidth = width - padding.left - padding.right;
  const innerHeight = height - padding.top - padding.bottom;

  for (let x = padding.left; x <= width - padding.right; x += innerWidth / 4) {
    const line = document.createElementNS('http://www.w3.org/2000/svg', 'line');
    line.setAttribute('x1', x); line.setAttribute('y1', padding.top); line.setAttribute('x2', x); line.setAttribute('y2', height - padding.bottom); line.setAttribute('class', 'chart-grid');
    svg.appendChild(line);
  }
  for (let y = padding.top; y <= height - padding.bottom; y += innerHeight / 3) {
    const line = document.createElementNS('http://www.w3.org/2000/svg', 'line');
    line.setAttribute('x1', padding.left); line.setAttribute('y1', y); line.setAttribute('x2', width - padding.right); line.setAttribute('y2', y); line.setAttribute('class', 'chart-grid');
    svg.appendChild(line);
  }

  const axisX = document.createElementNS('http://www.w3.org/2000/svg', 'line');
  axisX.setAttribute('x1', padding.left); axisX.setAttribute('y1', height - padding.bottom); axisX.setAttribute('x2', width - padding.right); axisX.setAttribute('y2', height - padding.bottom); axisX.setAttribute('class', 'chart-axis');
  svg.appendChild(axisX);

  const axisY = document.createElementNS('http://www.w3.org/2000/svg', 'line');
  axisY.setAttribute('x1', padding.left); axisY.setAttribute('y1', padding.top); axisY.setAttribute('x2', padding.left); axisY.setAttribute('y2', height - padding.bottom); axisY.setAttribute('class', 'chart-axis');
  svg.appendChild(axisY);

  const projected = points.map((point) => {
    const x = padding.left + ((Number(point.time_from_start_s) - minTime) / timeSpan) * innerWidth;
    const y = height - padding.bottom - ((Number(point.altitude) - minAltitude) / altitudeSpan) * innerHeight;
    return { x, y, altitude: Number(point.altitude), time: Number(point.time_from_start_s) };
  });

  const path = document.createElementNS('http://www.w3.org/2000/svg', 'polyline');
  path.setAttribute('points', projected.map((point) => `${point.x},${point.y}`).join(' '));
  path.setAttribute('class', 'altitude-line');
  svg.appendChild(path);

  projected.forEach((point, index) => {
    const circle = document.createElementNS('http://www.w3.org/2000/svg', 'circle');
    circle.setAttribute('cx', point.x); circle.setAttribute('cy', point.y); circle.setAttribute('r', index === 0 || index === projected.length - 1 ? 5 : 3); circle.setAttribute('class', `altitude-point ${index === 0 ? 'start' : index === projected.length - 1 ? 'end' : ''}`);
    circle.setAttribute('aria-label', `Altitude ${point.altitude} at ${point.time}s`);
    svg.appendChild(circle);
  });

  const xText = document.createElementNS('http://www.w3.org/2000/svg', 'text');
  xText.setAttribute('x', width - padding.right - 5); xText.setAttribute('y', height - 10); xText.setAttribute('class', 'chart-label'); xText.textContent = `${Math.round(maxTime)}s`;
  svg.appendChild(xText);

  const yText = document.createElementNS('http://www.w3.org/2000/svg', 'text');
  yText.setAttribute('x', 8); yText.setAttribute('y', padding.top + 8); yText.setAttribute('class', 'chart-label'); yText.textContent = `${Math.round(maxAltitude)} m`;
  svg.appendChild(yText);

  const rangeText = `${Math.round(minAltitude)}-${Math.round(maxAltitude)} m`;
  range.textContent = rangeText;
}

function renderArtifact() {
  const result = state.result;
  if (!result) { artifactView.textContent = 'Run a command to inspect its artifacts.'; return; }
  const source = state.artifact === 'cfr' ? result.layer1?.cfr : state.artifact === 'vmp' ? result.layer2?.vmp : state.artifact === 'mission' ? result.layer3?.mission : result.layer3?.tcs;
  artifactView.textContent = pretty(source);
  const details = document.querySelector('#pipeline-diagnostics');
  details.textContent = JSON.stringify({
    command: result.command,
    layer1: result.layer1 || { status: 'UNKNOWN' },
    layer2: result.layer2 || { status: 'UNKNOWN' },
    layer3: result.layer3 || { status: 'UNKNOWN' },
  }, null, 2);
}

function renderHistory() {
  const history = document.querySelector('#history'); history.innerHTML = '';
  state.history.forEach((entry) => {
    const row = document.createElement('div'); row.className = 'history-item';
    const marker = document.createElement('i'); marker.className = `history-status ${entry.status.toLowerCase()}`;
    const details = document.createElement('div'); details.className = 'history-run';
    const command = document.createElement('span'); command.className = 'history-command'; command.textContent = entry.command;
    const identity = document.createElement('small'); identity.className = 'history-identity';
    identity.textContent = `${entry.run_id} · ${entry.scenario_id} · ${entry.adapter_mode}`;
    const timestamp = document.createElement('small'); timestamp.className = 'history-time';
    timestamp.textContent = entry.timestamp_utc;
    details.append(command, identity, timestamp);
    const status = document.createElement('strong'); status.className = 'history-result'; status.textContent = entry.status;
    row.append(marker, details, status); history.appendChild(row);
  });
}

function exportHistory(format) {
  const report = {
    schema: 'mission_console_execution_history.v1',
    storage: 'in_memory_current_page_only',
    persistent: false,
    generated_at_utc: new Date().toISOString(),
    run_count: state.history.length,
    runs: state.history,
    limitations: [
      'History is bounded to the last 8 runs in this page and clears on refresh.',
      'Live telemetry is disabled for this offline demonstration.',
      'Layer 5 output is advisory only and does not authorize mission or flight-control actions.',
    ],
  };
  const markdown = [
    '# Mission Console Run History',
    '',
    `- Generated: ${report.generated_at_utc}`,
    '- Storage: in-memory for this page only; not persistent.',
    '- Evidence: actual backend responses from the selected adapter mode.',
    '- Live telemetry: disabled in this offline demonstration.',
    '- Layer 5: advisory only; no mission or flight-control authority.',
    '',
    '| Timestamp (UTC) | Run ID | Scenario ID | Scenario | Source | Result | L1 | L2 | L3 | L4 | L5 |',
    '|---|---|---|---|---|---|---|---|---|---|---|',
    ...state.history.map((entry) => {
      const result = entry.result || {};
      const cells = [
        entry.timestamp_utc,
        entry.run_id,
        entry.scenario_id,
        entry.scenario,
        entry.adapter_mode,
        entry.status,
        result.layer1?.status,
        result.layer2?.status,
        result.layer3?.status,
        result.layer4?.status,
        layer5DisplayStatus(result.layer5_advisory),
      ].map((value) => String(value ?? 'UNKNOWN').replaceAll('|', '\\|').replaceAll('\n', ' '));
      return `| ${cells.join(' | ')} |`;
    }),
    '',
    '## Limitations',
    '',
    ...report.limitations.map((limitation) => `- ${limitation}`),
    '',
  ].join('\n');
  const content = format === 'json' ? JSON.stringify(report, null, 2) : markdown;
  const mediaType = format === 'json' ? 'application/json' : 'text/markdown';
  const extension = format === 'json' ? 'json' : 'md';
  const link = document.createElement('a');
  link.href = `data:${mediaType};charset=utf-8,${encodeURIComponent(content)}`;
  link.download = `mission-console-history-${new Date().toISOString().replaceAll(':', '-')}.${extension}`;
  link.click();
}

function updateExecuteAvailability() {
  const webotsSelected = adapterMode.value === 'webots_simple';
  const blocked = webotsSelected && !liveExecutionAvailable;
  const button = document.querySelector('.execute-button');
  button.disabled = blocked || executionInProgress;
  button.title = blocked ? liveExecutionBlockReason : '';
}

function updateScenarioLab() {
  const enabled = adapterMode.value === 'offline_in_memory';
  const selectedScenario = scenarioSelect.value || 'healthy';
  scenarioLab.hidden = !enabled;
  scenarioSignal.disabled = ['healthy', 'non_interference'].includes(selectedScenario);
  const note = document.querySelector('#scenario-boundary-note');
  if (selectedScenario.startsWith('layer4_critical_')) {
    note.textContent = 'This controlled input enters the production Layer 4 transport boundary. The canonical producer rejects missing, stale, or invalid required telemetry before Layer 5; the result must remain NOT_ASSESSED, not healthy.';
  } else if (['layer4_warning_missing', 'layer4_warning_stale'].includes(selectedScenario)) {
    note.textContent = 'This optional-signal fault enters the production Layer 4 transport boundary. Canonical-v2 preserves supported optional fields as UNAVAILABLE with a reason; compass heading_deg is not emitted, so Layer 5 reports it as MISSING. Missing/stale altitude_agl_m prevents this AGL-referenced Layer 3 waypoint and Layer 5 is not reached.';
  } else if (selectedScenario === 'layer4_warning_invalid_value') {
    note.textContent = 'This invalid optional value enters the production Layer 4 transport boundary. Canonical construction rejects non-finite values for emitted fields; compass heading_deg is not emitted by canonical-v2, so Layer 5 reports it as MISSING and the input quality remains visible.';
  } else if (selectedScenario.startsWith('layer4_')) {
    note.textContent = 'This controlled input enters the production Layer 4 transport boundary. Invalid required telemetry is rejected before Layer 5; the result must remain NOT_ASSESSED, not healthy.';
  } else if (selectedScenario === 'constraint_violation') {
    note.textContent = 'The production Layer 2 validator receives a deterministic impossible speed constraint. Expect a Layer 2 rejection, Layer 3 not executed, and no Layer 4 submission.';
  } else if (selectedScenario === 'trajectory_adaptation') {
    note.textContent = 'The production Layer 2 validator and Layer 3 trajectory generator process the selected mission; inspect the emitted L3 mission and TCS v2.0 points. No flight-control output is generated.';
  } else if (['healthy', 'non_interference'].includes(selectedScenario)) {
    note.textContent = 'Healthy evidence is produced by the Layer 4 adapter and passed to the production Layer 5 runtime. No telemetry values are fabricated by the frontend.';
  } else {
    note.textContent = 'These fault-quality scenarios mutate an assessment copy after canonical-state construction. They test Layer 5 advisory behavior only and do not prove Layer 4 emitted those faults.';
  }
}

async function pollExecutionStatus(executionId, onStatus) {
  let attempts = 0;
  let unknownExecutionRetries = 0;
  const deadline = Date.now() + STATUS_POLL_TIMEOUT_MS;
  if (STATUS_POLL_INITIAL_DELAY_MS > 0) {
    await new Promise((resolve) => setTimeout(
      resolve,
      Math.min(STATUS_POLL_INITIAL_DELAY_MS, STATUS_POLL_TIMEOUT_MS),
    ));
  }
  while (attempts < STATUS_POLL_MAX_ATTEMPTS) {
    const remainingMs = deadline - Date.now();
    if (remainingMs <= 0) {
      throw new Error(`Status polling timed out after ${STATUS_POLL_TIMEOUT_MS} ms`);
    }
    attempts += 1;
    let response;
    const requestTimeoutMs = Math.min(STATUS_REQUEST_TIMEOUT_MS, remainingMs);
    const deadlineLimited = remainingMs <= STATUS_REQUEST_TIMEOUT_MS;
    const controller = new AbortController();
    let requestTimedOut = false;
    let timeoutHandle;
    try {
      const request = (async () => {
        let statusResponse;
        try {
          statusResponse = await fetch(`/status/${encodeURIComponent(executionId)}`, { signal: controller.signal });
        } catch (error) {
          throw new Error(`Status polling failed: ${error.message}`);
        }

        if (!statusResponse.ok) {
          let errorPayload = null;
          try {
            errorPayload = await statusResponse.json();
          } catch (error) {
            errorPayload = null;
          }
          if (statusResponse.status === 404) {
            if (
              errorPayload?.reason === 'Unknown execution identifier; no success is implied'
              && unknownExecutionRetries < STATUS_UNKNOWN_RETRY_LIMIT
            ) {
              unknownExecutionRetries += 1;
              return { execution_id: executionId, retryPending: true };
            }
            throw new Error(errorPayload?.reason || 'Execution record is unavailable or expired after a backend restart');
          }
          throw new Error(`${errorPayload?.error || 'STATUS_REQUEST_FAILED'} (${statusResponse.status}): ${errorPayload?.reason || errorPayload?.detail || errorPayload?.message || 'Backend status request failed'}`);
        }

        let statusPayload;
        try {
          statusPayload = await statusResponse.json();
        } catch (error) {
          throw new Error(`Status response was not valid JSON (${statusResponse.status})`);
        }
        if (!statusPayload || typeof statusPayload !== 'object' || Array.isArray(statusPayload)) {
          throw new Error('Status response was not a JSON object');
        }
        if (statusPayload.execution_id !== executionId) {
          throw new Error(`Execution status identity mismatch: expected ${executionId}, received ${statusPayload.execution_id || 'no execution ID'}`);
        }
        return statusPayload;
      })();
      const timeout = new Promise((resolve, reject) => {
        timeoutHandle = setTimeout(() => {
          requestTimedOut = true;
          controller.abort();
          reject(new Error('Status request timed out'));
        }, requestTimeoutMs);
      });
      response = await Promise.race([request, timeout]);
    } catch (error) {
      if (requestTimedOut) {
        if (deadlineLimited) {
          throw new Error(`Status polling timed out after ${STATUS_POLL_TIMEOUT_MS} ms`);
        }
        throw new Error(`Status request timed out after ${requestTimeoutMs} ms`);
      }
      throw new Error(`Status polling failed: ${error.message}`);
    } finally {
      clearTimeout(timeoutHandle);
    }
    if (response.retryPending) {
      await new Promise((resolve) => setTimeout(
        resolve,
        Math.min(STATUS_POLL_INTERVAL_MS, Math.max(0, deadline - Date.now())),
      ));
      continue;
    }
    onStatus(response);
    if (response.finished) return response;
    await new Promise((resolve) => setTimeout(
      resolve,
      Math.min(STATUS_POLL_INTERVAL_MS, Math.max(0, deadline - Date.now())),
    ));
  }
  throw new Error(`Status polling timed out after ${STATUS_POLL_MAX_ATTEMPTS} attempts`);
}

async function execute(command, scenarioConfig = null) {
  if (executionInProgress) return;
  updateExecuteAvailability();
  if (document.querySelector('.execute-button').disabled) return;
  executionInProgress = true;
  const requestSequence = ++activeExecutionRequest;
  document.querySelector('.execute-button').disabled = true;
  document.querySelector('.execute-button span:first-child').textContent = 'Running';
  try {
    const executionId = `exec-${crypto.randomUUID()}`;
    let requestError = null;
    const requestPayload = {
      command,
      adapter_mode: adapterMode.value,
      execution_id: executionId,
      ...geographicRequestOptions(),
    };
    if (adapterMode.value === 'in_memory_acceptance' && testRequestOptions) {
      requestPayload.test_only = testRequestOptions;
    }
    if (adapterMode.value === 'offline_in_memory') {
      requestPayload.scenario_config = scenarioConfig || {
        scenario: 'healthy',
        scenario_id: `console-healthy-${crypto.randomUUID()}`,
      };
    }
    const requestPromise = fetch('/command', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(requestPayload),
    }).then(async (response) => {
      const payload = await response.json();
      if (!response.ok) {
        throw new Error(`${payload.error || 'COMMAND_REQUEST_FAILED'}: ${payload.message || 'Backend command request failed'}`);
      }
      return payload;
    }).catch((error) => { requestError = error; return null; });
    await pollExecutionStatus(executionId, (executionStatus) => {
      if (requestSequence !== activeExecutionRequest) return;
      renderFlightExecution({
        adapter_mode: executionStatus.adapter_mode,
        mode_label: executionStatus.mode_label,
        flight_execution: executionStatus.flight_execution,
      });
    });
    const result = await requestPromise;
    if (requestSequence !== activeExecutionRequest) return;
    if (!result) throw requestError || new Error('Command request returned no result');
    state.result = result;
    state.artifact = 'cfr';
    const runStatus = result.status || (
      result.layer1?.status === 'REJECTED'
      || result.layer2?.status === 'REJECTED'
      || result.layer3?.status === 'REJECTED'
        ? 'REJECTED'
        : 'ERROR'
    );
    state.history.unshift({
      run_id: result.run_id || result.execution_id || executionId,
      scenario_id: result.scenario_id || scenarioConfig?.scenario_id || 'interactive',
      scenario: result.acceptance_evidence?.scenario || scenarioConfig?.scenario || 'interactive',
      timestamp_utc: new Date().toISOString(),
      adapter_mode: result.adapter_mode || adapterMode.value,
      command,
      status: runStatus,
      result,
    });
    state.history = state.history.slice(0, 8);
    renderPresets(result.presets);
    renderStages(result);
    renderLatency(result);
    renderIdentity(result);
    renderLayer4(result);
    renderLayer5(result);
    renderTrajectory(result.layer3?.tcs);
    renderMap(result.layer3?.tcs);
    renderAltitudeProfile(result.layer3?.tcs);
    renderArtifact();
    renderHistory();
  } catch (error) {
    if (requestSequence === activeExecutionRequest) {
      document.querySelector('#execution-label').textContent = `Transport error: ${error.message}`;
    }
  } finally {
    if (requestSequence === activeExecutionRequest) {
      executionInProgress = false;
      document.querySelector('.execute-button span:first-child').textContent = 'Execute';
      updateExecuteAvailability();
    }
  }
}

form.addEventListener('submit', (event) => { event.preventDefault(); execute(input.value); });
document.querySelector('#run-offline-scenario').addEventListener('click', () => {
  adapterMode.value = 'offline_in_memory';
  updateScenarioLab();
  execute(input.value, {
    scenario: scenarioSelect.value,
    scenario_id: `console-${scenarioSelect.value}-${crypto.randomUUID()}`,
    signal_id: scenarioSignal.value,
  });
  document.querySelector('#export-console-history-json').addEventListener('click', () => exportHistory('json'));
  document.querySelector('#export-console-history-markdown').addEventListener('click', () => exportHistory('markdown'));
});
adapterMode.addEventListener('change', () => {
  const label = modeLabels[adapterMode.value];
  document.querySelector('#selected-mode-label').textContent = label;
  document.querySelector('#adapter-mode-label').textContent = label;
  updateScenarioLab();
  updateExecuteAvailability();
});
document.querySelectorAll('#artifact-tabs button').forEach((button) => button.addEventListener('click', () => { document.querySelectorAll('#artifact-tabs button').forEach((item) => item.classList.remove('active')); button.classList.add('active'); state.artifact = button.dataset.artifact; renderArtifact(); }));

function setReadinessElement(id, text, stateName) {
  const element = document.querySelector(id);
  element.textContent = text;
  element.dataset.state = stateName;
}

function formatAge(receivedEpochSeconds) {
  if (!Number.isFinite(receivedEpochSeconds)) return 'No accepted receipt';
  const ageSeconds = Math.max(0, (Date.now() / 1000) - receivedEpochSeconds);
  return `${ageSeconds.toFixed(ageSeconds < 10 ? 2 : 1)} s since receive`;
}

async function refreshPlanningReadiness() {
  let telemetry = null;
  let planning = null;
  try {
    const [telemetryResponse, planningResponse] = await Promise.all([
      fetch('/api/telemetry', { cache: 'no-store' }),
      fetch('/api/planning-state', { cache: 'no-store' }),
    ]);
    if (!telemetryResponse.ok) throw new Error(`Telemetry status unavailable (${telemetryResponse.status})`);
    if (!planningResponse.ok) throw new Error(`Planning status unavailable (${planningResponse.status})`);
    telemetry = await telemetryResponse.json();
    planning = await planningResponse.json();
  } catch (error) {
    liveExecutionAvailable = false;
    liveExecutionBlockReason = error.message;
    setReadinessElement('#telemetry-readiness', 'UNKNOWN', 'unknown');
    setReadinessElement('#planning-readiness', 'BLOCKED', 'blocked');
    document.querySelector('#provider-status').textContent = error.message;
    document.querySelector('#planning-reason').textContent = error.message;
    updateExecuteAvailability();
    return;
  }

  const telemetryAvailable = telemetry.available === true;
  liveExecutionAvailable = telemetryAvailable;
  liveExecutionBlockReason = telemetryAvailable
    ? ''
    : `${telemetry.reason_code || telemetry.provider_status || 'WEBOTS_TELEMETRY_UNAVAILABLE'}: ${telemetry.detail || 'Webots telemetry is unavailable or stale'}`;
  setReadinessElement('#telemetry-readiness', telemetryAvailable ? 'AVAILABLE' : telemetry.provider_status || 'UNAVAILABLE', telemetryAvailable ? 'ready' : 'blocked');
  setReadinessElement('#planning-readiness', planning.planning_ready ? 'READY' : 'BLOCKED', planning.planning_ready ? 'ready' : 'blocked');
  setReadinessElement('#execution-readiness', 'DISABLED', 'disabled');
  document.querySelector('#provider-status').textContent = telemetry.provider_status || telemetry.reason_code || 'UNKNOWN';
  document.querySelector('#provider-identity').textContent = [telemetry.bridge_run_id || '--', telemetry.provider_session_id || '--'].join(' / ');
  document.querySelector('#telemetry-age').textContent = formatAge(telemetry.provider_receive_epoch_s);
  document.querySelector('#planning-reason').textContent = planning.detail || planning.reason_code || 'Planning state unavailable';
  updateExecuteAvailability();
}

async function initialize() {
  try {
    const healthResponse = await fetch('/api/health');
    if (!healthResponse.ok) throw new Error(`Health check failed (${healthResponse.status})`);
    const health = await healthResponse.json();
    if (health.in_memory_acceptance_enabled === true) {
      const option = document.createElement('option');
      option.value = 'in_memory_acceptance';
      option.textContent = modeLabels.in_memory_acceptance;
      adapterMode.appendChild(option);
    }
    if (health.offline_in_memory_available === true) {
      const option = document.createElement('option');
      option.value = 'offline_in_memory';
      option.textContent = modeLabels.offline_in_memory;
      adapterMode.appendChild(option);
    }
    updateScenarioLab();
    const presetsResponse = await fetch('/api/presets');
    if (!presetsResponse.ok) throw new Error(`Preset loading failed (${presetsResponse.status})`);
    const presetData = await presetsResponse.json();
    if (!Array.isArray(presetData.presets)) throw new Error('Preset response is invalid');
    renderPresets(presetData.presets);
    await refreshPlanningReadiness();
    window.setInterval(refreshPlanningReadiness, 5000);
  } catch (error) {
    document.querySelector('#startup-status').textContent = `Dashboard initialization failed: ${error.message}`;
    renderPresets([]);
  }
}

scenarioSelect.addEventListener('change', updateScenarioLab);

initialize();
