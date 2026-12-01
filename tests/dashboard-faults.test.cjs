const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {join} = require('node:path');
const {test} = require('node:test');
const vm = require('node:vm');

const source = readFileSync(join(__dirname, '../web/root.js'), 'utf8');
function section(start, end) {
  const from = source.indexOf(start), to = source.indexOf(end, from);
  assert.ok(from >= 0 && to > from, `Missing dashboard section: ${start}`);
  return source.slice(from, to);
}

function dashboard() {
  function element() {
    const classes = new Set(['hidden']);
    return {
      dataset: {}, textContent: '', children: [],
      classList: {add: name => classes.add(name), remove: name => classes.delete(name),
        contains: name => classes.has(name),
        toggle: (name, force) => force ? classes.add(name) : classes.delete(name)},
      replaceChildren() { this.children = []; },
      appendChild(child) { this.children.push(child); },
      setAttribute() {},
    };
  }
  const elements = new Map();
  const get = id => {
    if (!elements.has(id)) elements.set(id, element());
    return elements.get(id);
  };
  const context = vm.createContext({
    $: get, txt: (id, value) => { get(id).textContent = value; },
    document: {createElement: element}, asicPowerBusy: false, asicRestartBusy: false,
    fetch: async () => ({ok: false, status: 500,
      json: async () => ({error: 'ESP_FAIL'})}),
    // Legacy dismissal must not suppress the first status on a new page visit.
    sessionStorage: {getItem: () => 'no BM1370 detected'},
  });
  vm.runInContext(section("let dismissedFault=", "$('risk-cancel')") +
    section('function setFault(', 'function setUnsupportedBoard(') +
    section('function setBoot(', 'function setMetric(') +
    section('async function applyAsicPower(', 'async function setAsicPower(') +
    section('async function swarmDeviceAction(', 'async function refreshSwarm(') +
    section('function setAsicPowerButton(', 'function setOverclock('), context);
  return {
    get,
    status(s) { context.setFault(s); context.setBoot(s); context.setAsicPowerButton(s); },
    visible() { return !get('fault-panel').classList.contains('hidden'); },
    retry() { return context.applyAsicPower(true, true); },
    swarmRetry() { return context.swarmDeviceAction({local: true}, 'asic-on'); },
  };
}

const stopped = {asic_power_enabled: false, asic_ready: false, booting: false,
  hardware_fault: false, power_fault: 0, hardware_fault_msg: 'no BM1370 detected'};

test('AxeOS install controls follow server eligibility even with a selected file', async () => {
  const elements = new Map();
  const get = id => {
    if (!elements.has(id)) elements.set(id, {classList: {toggle() {}}, files: [{}]});
    return elements.get(id);
  };
  const context = vm.createContext({
    $: get, val: () => 'single', txt: (id, value) => { get(id).textContent = value; },
    axeosInstallAvailable: false, axeosUploadInFlight: false,
    confirm: () => { assert.fail('ineligible install opened a confirmation'); },
  });
  vm.runInContext(section('function setAxeosInstallState(', "$('axeos-format').onchange="), context);
  context.syncAxeosInstallControls();
  assert.equal(get('axeos-install').disabled, true);
  assert.equal(get('axeos-install-state').textContent, 'UNAVAILABLE');
  assert.match(get('axeos-install-summary').textContent, /USB/);
  await context.installAxeos();

  context.axeosInstallAvailable = true;
  context.syncAxeosInstallControls();
  assert.equal(get('axeos-install').disabled, false);
  assert.equal(get('axeos-install-state').textContent, 'READY');
  context.axeosUploadInFlight = true;
  context.syncAxeosInstallControls();
  assert.equal(get('axeos-install').disabled, true);
});

test('board profiles supply stock tuning, calibration, and voltage input precision', () => {
  for (const profile of [
    {clock: 400, voltage: 1150, presets: [350, 375, 380, 400, 410], step: '5'},
    {clock: 490, voltage: 1166, presets: [400, 425, 450, 475, 485, 490, 500, 525, 550, 575], step: '1', minCore: 990},
    {clock: 425, voltage: 1400, presets: [400, 425, 450, 475, 485, 500, 525, 550, 575, 600],
      step: '5', minCore: 1100, maxCore: 1450, maxSafety: 1500},
  ]) {
    const select = {
      options: [],
      replaceChildren(...options) { this.options = options; },
      appendChild(option) { this.options.push(option); },
    };
    const labels = {};
    const safetyField = {};
    const context = vm.createContext({
      $: id => id === 'limit-asic-voltage-max' ? safetyField : select,
      document: {createElement: () => ({})},
      txt: (id, value) => { labels[id] = value; },
      CAL_TARGET_TEMP_C: 61, CAL_MIN_MV: 750, syncPreset() {}, syncOverclockEnabled() {},
    });
    vm.runInContext(section('const MAX_FREQUENCY=', 'const AUTO_CLOCK_MAX_WATTS_DEFAULT=') +
      section('function clamp(', 'function presetParts(') +
      section('function calibrationTune(', 'function setCalibrationFields('), context);

    context.buildPresets();
    assert.equal(select.options[0].value, '525,1150');
    assert.equal(context.calibrationTune(1200).frequency_mhz, 600);
    context.updateClockProfile({
      stock_frequency_mhz: profile.clock, stock_voltage_mv: profile.voltage,
      clock_presets_mhz: profile.presets, core_target_min_mv: profile.minCore,
      core_target_max_mv: profile.maxCore, core_safety_max_mv: profile.maxSafety,
    });
    assert.deepEqual(select.options.map(option => option.value),
      [`${profile.clock},${profile.voltage}`, 'custom',
        ...profile.presets.filter(frequency => frequency !== profile.clock)
          .map(frequency => `${frequency},${profile.voltage}`)]);
    assert.equal(select.step, profile.step);
    assert.equal(select.min, profile.minCore || 700);
    assert.equal(select.max, profile.maxCore || 1370);
    assert.equal(safetyField.max, profile.maxSafety || 1400);
    assert.equal(labels['calibration-floor'], profile.minCore || 750);
    assert.equal(context.calibrationTune(profile.voltage).frequency_mhz, profile.clock);
    assert.equal(labels['calibration-clock'], `${profile.clock} MHz / 61 C`);
    assert.ok(labels['oc-preset-warning'].includes(`${profile.presets.at(-1)} MHz`));
  }
});

test('12 V profiles change default limits and allowed input without overwriting saved values', () => {
  const elements = new Map();
  const get = id => {
    if (!elements.has(id)) elements.set(id, {value: '', classList: {toggle() {}}});
    return elements.get(id);
  };
  const context = vm.createContext({
    $: get,
    n: (value, precision) => Number(value).toFixed(precision),
    setVal: (id, value) => { get(id).value = value; },
  });
  vm.runInContext('let coreSafetyMaxMv=1400;'+
    section('const LIMIT_DEFAULTS=', 'const REFRESH_WARN_MS=')+
    section('function setLimitRangeMode(', 'function syncPoolDifficulty('), context);
  get('limit-input-voltage-min').value = 11200;
  context.updatePowerProfile({power_profile: {
    vin_stop_low_mv: 11000, vin_watch_low_mv: 11500, vin_watch_high_mv: 13200,
    vin_stop_high_mv: 14800, vin_stop_low_min_mv: 11000, vin_stop_low_max_mv: 12000,
    vin_stop_high_min_mv: 12000, core_min_mv: 835, iout_warn_da: 250, iout_fault_da: 300,
  }});
  assert.equal(get('limit-input-voltage-min').value, 11200);
  assert.equal(get('limit-input-voltage-min').min, 11000);
  assert.equal(get('limit-input-voltage-max').max, 14800);
  assert.equal(get('limit-iout-fault').max, 30);
  context.setDefaultLimits();
  assert.equal(get('limit-input-voltage-min').value, 11000);
  assert.equal(get('limit-input-voltage-expected-min').value, 11500);
  assert.equal(get('limit-input-voltage-max').value, 14800);
  assert.equal(get('limit-asic-voltage-min').value, 835);
  assert.equal(get('limit-iout-fault').value, '30.0');
});

test('failed ASIC startup shows the reason and permits a manual retry', () => {
  const ui = dashboard();
  ui.status(stopped);
  assert.equal(ui.visible(), true);
  assert.equal(ui.get('fault-title').textContent, 'ASIC Stopped');
  assert.equal(ui.get('fault-reasons').children[0].textContent, stopped.hardware_fault_msg);
  assert.equal(ui.get('oc-asic-power').disabled, false);
  assert.equal(ui.get('oc-asic-power').textContent, 'Turn On');
});

test('board 204 exposes start and stop mining controls', () => {
  const ui = dashboard();
  ui.status({...stopped, asic_power_switch: false});
  assert.equal(ui.get('oc-asic-power').textContent, 'Start Mining');
  ui.status({...stopped, asic_power_switch: false, asic_power_enabled: true, asic_ready: true});
  assert.equal(ui.get('oc-asic-power').textContent, 'Stop Mining');
});

test('startup hides the terminal banner, successful startup and manual off stay clear', () => {
  const ui = dashboard();
  ui.status({...stopped, booting: true});
  assert.equal(ui.visible(), false);
  assert.equal(ui.get('oc-asic-power').disabled, true);
  assert.equal(ui.get('boot-panel').classList.contains('hidden'), false);
  ui.status({...stopped, booting: true, hardware_fault_msg: ''});
  assert.equal(ui.get('boot-panel').classList.contains('hidden'), false);
  ui.status({...stopped, asic_power_enabled: true, asic_ready: true, hardware_fault_msg: ''});
  assert.equal(ui.visible(), false);
  ui.status({...stopped, hardware_fault_msg: ''});
  assert.equal(ui.visible(), false);
});

test('safety shutdown remains visible and prevents re-enabling the ASIC', () => {
  const ui = dashboard();
  ui.status({...stopped, hardware_fault: true, power_fault: 1});
  assert.equal(ui.visible(), true);
  assert.equal(ui.get('fault-title').textContent, 'Safety Shutdown');
  assert.equal(ui.get('oc-asic-power').disabled, true);
  ui.status({...stopped, hardware_fault: true, unsupported_board: true});
  assert.equal(ui.visible(), false);
});

test('dismissal lasts for the current occurrence and page visit only', () => {
  const ui = dashboard();
  ui.status(stopped);
  ui.get('fault-close').onclick();
  ui.status(stopped);
  assert.equal(ui.visible(), false);
  ui.status({...stopped, booting: true});
  ui.status(stopped);
  assert.equal(ui.visible(), true);
  const freshVisit = dashboard();
  freshVisit.status(stopped);
  assert.equal(freshVisit.visible(), true);
});

test('diagnostic text is rendered literally', () => {
  const ui = dashboard();
  const reason = 'VIN < 4.8V; <img src=x onerror=alert(1)>';
  ui.status({...stopped, hardware_fault_msg: reason});
  assert.equal(ui.get('fault-reasons').children[0].textContent, reason);
});

test('a manual retry reopens an identical dismissed failure without an interim poll', async () => {
  const ui = dashboard();
  ui.status(stopped);
  ui.get('fault-close').onclick();
  await assert.rejects(ui.retry(), /ESP_FAIL/);
  ui.status(stopped);
  assert.equal(ui.visible(), true);
  ui.get('fault-close').onclick();
  await ui.swarmRetry();
  ui.status(stopped);
  assert.equal(ui.visible(), true);
});
