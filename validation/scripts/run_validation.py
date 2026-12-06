"""Read-only source validation for BODY 6L + EXT 4L. Stdlib only.

Run from any directory: python3 <this file> [native|firmware|spice|all]
Only this experiment directory is written. Hardware/firmware deployment is excluded.
"""
from pathlib import Path
import csv
import hashlib
import json
import os
import re
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
import zipfile

ROOT = Path(__file__).resolve().parents[1]
SOURCES = json.loads((ROOT / 'sources.json').read_text())
for folder in ['logs', 'results', 'netlists', 'waveforms', 'build']:
    (ROOT / folder).mkdir(exist_ok=True)


def save(name, obj):
    (ROOT / 'results' / name).write_text(json.dumps(obj, ensure_ascii=False, indent=2) + '\n')


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def command(name, args, cwd=ROOT, env=None, timeout=180):
    start = time.monotonic()
    try:
        p = subprocess.run(list(map(str, args)), cwd=cwd, env=env, capture_output=True,
                           text=True, timeout=timeout)
        code, log = p.returncode, p.stdout + '\nSTDERR:\n' + p.stderr
    except subprocess.TimeoutExpired as e:
        code, log = 124, str(e.stdout) + '\nTIMEOUT\n' + str(e.stderr)
    (ROOT / 'logs' / (name + '.log')).write_text(log)
    row = dict(id=name, command=list(map(str, args)), exit_code=code,
               seconds=round(time.monotonic() - start, 3), log='logs/' + name + '.log')
    print(name, code, row['seconds'], flush=True)
    return row, log


def netlist(path):
    tree = ET.parse(path).getroot()
    components = {c.attrib['ref']: dict(value=c.findtext('value'),
                  dnp=c.find('property[@name="dnp"]') is not None)
                  for c in tree.findall('components/comp')}
    pins = {n.attrib['ref'] + '.' + n.attrib['pin']: net.attrib['name'].lstrip('/')
            for net in tree.findall('nets/net') for n in net.findall('node')}
    return components, pins


def native():
    rows = []
    base = Path(SOURCES['independent_package'])
    old = json.loads((base / '05检查证据/DRC/body_stored.json').read_text())['violations']
    def signature(v):
        return v['type'], tuple(sorted(x['uuid'] for x in v.get('items', [])))
    expected = sorted(map(signature, old))
    for board, stem in [('body6', 'body_R22G'), ('extension4', 'V13_extension_board')]:
        folder = ROOT / 'inputs' / board
        for refill in [False, True]:
            name = board + ('_refilled' if refill else '_stored')
            out = ROOT / 'results' / (name + '.json')
            if out.exists(): out.unlink()
            args = ['kicad-cli', 'pcb', 'drc', '--format', 'json', '--schematic-parity',
                    '--severity-all', '-o', out]
            if refill:
                args += ['--refill-zones']
            row, _ = command(name, args + [folder / (stem + '.kicad_pcb')])
            if out.exists():
                data = json.loads(out.read_text())
                violations = data.get('violations', [])
                row.update(violations=len(violations), unconnected=len(data.get('unconnected_items', [])),
                           parity=len(data.get('schematic_parity', [])))
                # Preserve and identify the two SW1 exceptions. Never suppress or change rules.
                exceptions_ok = (sorted(map(signature, violations)) == expected
                                 if board == 'body6' else not violations)
                row['status'] = ('MATCHES_EXISTING_SW1_EXCEPTIONS' if board == 'body6' else 'PASS') if (
                    row['exit_code'] == 0 and not row['unconnected'] and not row['parity'] and exceptions_ok
                ) else 'REVIEW'
            rows.append(row)
        out = ROOT / 'results' / (board + '_erc.json')
        if out.exists(): out.unlink()
        row, _ = command(board + '_erc', ['kicad-cli', 'sch', 'erc', '--format', 'json',
                           '--severity-all', '-o', out, folder / (stem + '.kicad_sch')])
        if out.exists():
            data = json.loads(out.read_text())
            violations = [v for sheet in data.get('sheets', []) for v in sheet.get('violations', [])]
            row.update(violations=len(violations), types=sorted({v['type'] for v in violations}),
                       status='PASS' if not violations and row['exit_code'] == 0 else 'REVIEW')
        rows.append(row)
        xml_out = ROOT / 'results' / (board + '.xml')
        if xml_out.exists(): xml_out.unlink()
        row, _ = command(board + '_netlist', ['kicad-cli', 'sch', 'export', 'netlist',
                           '--format', 'kicadxml', '-o', xml_out,
                           folder / (stem + '.kicad_sch')])
        if row['exit_code'] != 0 or not xml_out.exists():
            raise RuntimeError('Fresh netlist export failed: ' + board)
        rows.append(row)
    save('native_execution.json', rows)

    body, bp = netlist(ROOT / 'results/body6.xml')
    ext, ep = netlist(ROOT / 'results/extension4.xml')
    old_ext, old_ep = netlist(ROOT / 'inputs/extension6_reference.xml')
    differences = [k for k in set(ep) | set(old_ep) if ep.get(k) != old_ep.get(k)]
    comp_diff = [k for k in set(ext) | set(old_ext) if ext.get(k) != old_ext.get(k)]
    checks = []
    def check(name, actual, expected_value):
        checks.append(dict(id=name, actual=actual, expected=expected_value,
                           status='PASS' if actual == expected_value else 'FAIL'))
    check('EXT4_vs_EXT6_pin_nets', differences, [])
    check('EXT4_vs_EXT6_values_DNP', comp_diff, [])
    contracts = {
        'body6': {'J4.1':'GND','J4.2':'NECK_PWR','J4.3':'NECK_DATA',
                  'J7.1':'SWCLK','J7.3':'SWDIO','J7.4':'BODY_3V3','J7.5':'GND','J7.6':'NRST',
                  'U11.10':'VOLTAGE_PWM','U11.6':'SERVO_V_ADC','U11.9':'POWER_KILL',
                  'U4.6':'BOOST_EN_HW','U6.A1':'OV_TRIP','U6.A2':'OV_SENSE',
                  'U11.5':'BAT_ADC','U11.7':'CURRENT_ADC','U11.11':'TEMP_ADC',
                  'U11.18':'I2C_SCL','U11.19':'I2C_SDA',
                  'U11.20':'IMU_ACC_INT','U11.1':'IMU_GYR_INT',
                  'U12.8':'I2C_SCL','U12.9':'I2C_SDA',
                  'U12.16':'IMU_ACC_INT','U12.12':'IMU_GYR_INT'},
        'extension4': {'J2.1':'GND','J2.2':'NECK_DATA','J3.1':'GND','J3.2':'FAN_5V',
                       'J4.1':'GND','J4.2':'RGB_DATA','J4.3':'RGB_5V',
                       'J6.1':'TOF_3V3','J6.2':'GND','J6.3':'TOF_SDA','J6.4':'TOF_SCL',
                       'J6.5':'TOF_LPN','J6.6':'TOF_INT','J6.7':'TOF_NCS','J6.8':'TOF_MODE',
                       'J7.1':'LIGHT_LED_PLUS','J7.2':'GND','J1.11':'BUS_TX_EN',
                       'J1.3':'I2C2_SDA','J1.5':'I2C2_SCL','U3.6':'3V3',
                       'U1.8':'I2C2_SCL','U1.9':'I2C2_SDA',
                       'U1.16':'IMU_ACC_INT','U1.12':'IMU_GYR_INT',
                       'J1.13':'IMU_ACC_INT','J1.15':'IMU_GYR_INT'}
    }
    for board, mapping in contracts.items():
        pins = bp if board == 'body6' else ep
        for pin, net in mapping.items():
            check(board + ':' + pin, pins.get(pin), net)
    for ref in ['F5','FB1','R37']:
        check('body_DNP_' + ref, body[ref]['dnp'], True)
    for ref in ['R23','R25','R63','R64','R65','R66']:
        check('ext_DNP_' + ref, ext[ref]['dnp'], True)
    check('ext_fitted_R24', ext['R24']['dnp'], False)
    for ref, value in [('R13','100k'),('R14','22k'),('R15','1k'),('C16','100nF'),
                       ('R10','4.7k'),('R11','4.7k')]:
        check('body_sensor_component_'+ref, body[ref], dict(value=value,dnp=False))
    # Match every device value/DNP represented by historical current-body XML.
    old_body, obp = netlist(Path(SOURCES['historical_spice']) / 'inputs/current/body.xml')
    power_refs = ['U4','U6','U7','Q6','Q7','R21','R22','R23','R24','R25','R27',
                  'R28','R29','R30','R31','R32','R34','R35','R46','C28','C29','C30','C31','C34','C44']
    check('body_spice_component_alignment',
          [r for r in power_refs if body.get(r) != old_body.get(r)], [])
    check('body_spice_pin_alignment', [pin for pin in set(bp) | set(obp)
          if pin.split('.')[0] in power_refs and bp.get(pin) != obp.get(pin)], [])
    save('contracts.json', checks)
    with (ROOT / 'results/current_connector_pins.csv').open('w') as f:
        w = csv.writer(f); w.writerow(['board','reference.pin','net'])
        for board, pins in [('body6',bp),('extension4',ep)]:
            for pin, net in sorted(pins.items()):
                if pin.startswith('J'): w.writerow([board,pin,net])
    save('components_pins.json', dict(body6=dict(components=body,pins=bp),
                                     extension4=dict(components=ext,pins=ep)))
    zips = [base/'01身体板打板上传/BODY_身体板_独立裸板_6L_20261109.zip',
            Path(SOURCES['extension4_package'])/'01裸板打板上传/EXT_扩展板_四层_独立裸板_20261111.zip']
    expected_sha = ['38666e5172b8e3134c2b22853a0e3d1dec7d820f9f575c0bb1bdb0aa02af6f59',
                    '93785682249106fd82104412633a111a2b3980182671edac183dcf3332541f5e']
    archives = []
    for p, digest, count in zip(zips, expected_sha, [14,12]):
        with zipfile.ZipFile(p) as z:
            crc_bad = z.testzip(); names = z.namelist()
        actual = sha(p)
        archives.append(dict(path=str(p),sha256=actual,crc_bad=crc_bad,entries=names,
                             status='PASS' if actual == digest and crc_bad is None and len(names)==count else 'FAIL'))
    save('manufacturing_archives.json', archives)


def firmware():
    root = ROOT / 'inputs/firmware'
    p = 'R22_power_control/power_control.c'
    v = 'R22_voltage_control/voltage_control.c'
    s = 'R22_shutdown_bus/shutdown_bus.c'
    tests = {
        'power': [p,'R22_power_control/test_power_control.c'],
        'completion_pattern': ['R22_power_control/completion_pattern.c','R22_power_control/test_completion_pattern.c'],
        'voltage': [v,'R22_voltage_control/test_voltage_control.c'],
        'voltage_feedback': [v,'R22_voltage_control/tests/test_feedback.c'],
        'button_power': [v,p,'R22_button_control/button_control.c','R22_button_control/test_button_control.c'],
        'uv': [p,'R22_uv_shutdown/uv_shutdown.c','R22_uv_shutdown/test_uv_shutdown.c'],
        'shutdown_bus': [p,s,'R22_shutdown_bus/test_shutdown_bus.c'],
        'ack_120s': [p,s,'R22_shutdown_bus/test_timed_shutdown.c'],
        'final_tx': ['R22_shutdown_bus/final_tx.c','R22_shutdown_bus/test_final_tx.c'],
        'prefab_integration': [p,v,s,'R22_uv_shutdown/uv_shutdown.c','R22_prefab_policy/prefab_uv.c',
                               'R22_prefab_policy/test_prefab_uv.c']
    }
    rows=[]
    includes = [a for d in root.iterdir() if d.is_dir() for a in ['-I', str(d)]]
    for name, files in tests.items():
        exe=ROOT/'build'/name
        row, _ = command('compile_'+name, ['gcc','-std=c11','-O2','-Wall','-Wextra','-Werror','-pedantic',
                           *includes,*[root/f for f in files],'-o',exe])
        if row['exit_code'] == 0:
            run, _ = command('host_'+name,[exe], timeout=60)
            row.update(run=run,status='PASS' if run['exit_code']==0 else 'FAIL')
        else:
            row['status']='FAIL'
        rows.append(row)
    save('firmware_execution.json', rows)


def spice():
    history=Path(SOURCES['historical_spice'])
    exe=history/'tools/ngspice-root/usr/bin/ngspice'
    env=os.environ.copy()
    env.update(LD_LIBRARY_PATH=str(history/'tools/ngspice-root/usr/lib/aarch64-linux-gnu'),
               SPICE_LIB_DIR=str(history/'tools/ngspice-root/usr/share/ngspice'),
               SPICE_SCRIPTS=str(history/'tools/ngspice-root/usr/share/ngspice/scripts'))
    (ROOT/'.spiceinit').write_text('set ngbehavior=ps\n')
    # Final decks only; no scripts that mutate historical results are imported.
    names=['current_OV_ramp_nominal','current_OV_ramp_early','current_OV_ramp_late',
           'cold_start_slow','cold_start_fast_delayed_clamp',
           'feedback_reset_high_KCL','feedback_load_command_KCL',
           'feedback_DC_vref_min','feedback_DC_nom','feedback_DC_vref_max',
           'input_sag_OV_min_corner_correct','input_sag_OV_nom_corner_correct','input_sag_OV_max_corner_correct',
           'finite_energy_nom_fixture2A','finite_energy_minC_late_hot_fixture2A']
    rows=[]
    for name in names:
        source=history/'netlists'/(name+'.cir')
        text=source.read_text()
        includes=[]
        def absolute_include(m):
            original=m.group(1); path=history/original
            includes.append(dict(path=str(path),sha256=sha(path)))
            return '.include "'+str(path)+'"'
        text=re.sub(r'\.include\s+"([^"]+)"',absolute_include,text,flags=re.I)
        # Keep full-resolution ASCII data, omit duplicate binary waveforms.
        text=re.sub(r'^write .*$', '', text, flags=re.M)
        deck=ROOT/'netlists'/(name+'.cir'); deck.write_text(text)
        dat=ROOT/'waveforms'/(name+'.dat')
        if dat.exists(): dat.unlink()  # An old output must never turn a failed replay into PASS.
        row,log=command('spice_'+name,[exe,'-b',deck],env=env,timeout=180)
        errors=[l for l in log.splitlines() if re.search(r'error|aborted|timestep too small|failed|warning',l,re.I)]
        summary={}
        if dat.exists():
            with dat.open() as f:
                headers=f.readline().split(); count=0; first=last=None
                mins=[float('inf')]*len(headers); maxs=[-float('inf')]*len(headers)
                for line in f:
                    values=list(map(float,line.split()))
                    if len(values)!=len(headers): raise ValueError('Malformed waveform: '+name)
                    if first is None: first=values[0]
                    last=values[0];count+=1
                    mins=[min(a,b) for a,b in zip(mins,values)]
                    maxs=[max(a,b) for a,b in zip(maxs,values)]
            summary=dict(rows=count,first_axis=first,last_axis=last,
                         ranges={h:dict(min=a,max=b) for h,a,b in zip(headers,mins,maxs)},sha256=sha(dat))
        analysis=re.search(r'^\s*(tran|dc)\s+(.*)$',text,re.M|re.I)
        def number(s):
            m=re.fullmatch(r'([\d.eE+-]+)([a-zA-Z]*)',s)
            return float(m[1])*{'':1,'m':1e-3,'u':1e-6,'n':1e-9,'p':1e-12,'k':1e3,'meg':1e6}[m[2].lower()]
        args=analysis[2].split()
        expected_end=number(args[1] if analysis[1].lower()=='tran' else args[2])
        full_window=bool(summary) and abs(summary['last_axis']-expected_end)<=max(abs(expected_end)*1e-7,1e-12)
        complete=row['exit_code']==0 and full_window and not errors
        row.update(status='COMPLETE_MODEL_ONLY' if complete else 'INCOMPLETE',
                   model_scope='Historical local circuit/fixture, not complete TPS61288 or EXT4 extracted model',
                   source_deck=str(source),source_sha256=sha(source),adapted_sha256=sha(deck),
                   include_sources=includes,analysis=analysis[0].strip(),expected_end=expected_end,
                   full_window=full_window,errors=errors,waveform=summary)
        rows.append(row);save('spice_execution.json',rows)


def unchanged():
    rows=json.loads((ROOT/'source_manifest.json').read_text())
    failures=[r['source'] for r in rows if sha(r['source']) != r['sha256']]
    snapshot_changes=[r['snapshot'] for r in rows if sha(r['snapshot']) != r['sha256']]
    save('source_preservation.json',dict(files=len(rows),changed=failures,
         snapshot_changes=snapshot_changes,all_unchanged=not failures and not snapshot_changes))


if __name__=='__main__':
    mode=sys.argv[1] if len(sys.argv)>1 else 'all'
    if mode not in ['all','native','firmware','spice']: raise SystemExit('Use all|native|firmware|spice')
    for name,run in [('native',native),('firmware',firmware),('spice',spice)]:
        if mode in ['all',name]: run()
    unchanged()
