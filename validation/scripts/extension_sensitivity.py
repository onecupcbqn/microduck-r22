"""EXT4 passive/ideal-driver sensitivity fixtures, not chip or PCB parasitic models.

Actual series resistor values are checked against the freshly exported netlist.
Unknown driver strength, host pull-ups and harness capacitance are swept, not asserted.
All output is local; no actual bus is driven.
"""
from run_validation import ROOT, SOURCES, command, save, sha
from pathlib import Path
import json
import os
import re


def main():
    current = json.loads((ROOT/'results/components_pins.json').read_text())
    ext = current['extension4']['components']
    body = current['body6']['components']
    assert ext['R40']['value'] == '220R' and not ext['R40']['dnp']
    assert ext['R21']['value'] == '47R' and ext['R23']['dnp']
    assert ext['R61']['value'] == ext['R62']['value'] == '0R TUNE'
    assert body['R40']['value'] == '33' and body['R45']['value'] == '47'
    history = Path(SOURCES['historical_spice'])
    exe = history/'tools/ngspice-root/usr/bin/ngspice'
    env = os.environ.copy()
    env.update(LD_LIBRARY_PATH=str(history/'tools/ngspice-root/usr/lib/aarch64-linux-gnu'),
               SPICE_LIB_DIR=str(history/'tools/ngspice-root/usr/share/ngspice'),
               SPICE_SCRIPTS=str(history/'tools/ngspice-root/usr/share/ngspice/scripts'))
    cases = []
    for pull in [1000,2200,4700]:
        for cap in [100,500,1500]:
            cases.append((f'ext_i2c_r{pull}_c{cap}', f'''I2C passive release; unknown host pull-up swept
VCC VCC 0 3.3
RPULL VCC SDA {pull}
R61 SDA LINE .001
CLINE LINE 0 {cap}p
VREL EN 0 PWL(0 3.3 999n 3.3 1u 0 10u 0)
SOD LINE 0 EN 0 SWMOD
.model SWMOD SW(Ron=20 Roff=1e12 Vt=1.65 Vh=0)
''', ['v(LINE)'], 10e-6,
                ['meas tran tr_30_70 TRIG v(LINE) VAL=.99 RISE=1 TARG v(LINE) VAL=2.31 RISE=1'],
                dict(pullup_ohm=pull,line_cap_pf=cap,open_drain_ohm=20,
                     note='No on-board I2C pull-up found; host/module effective pull-up is unknown.')))
    for cap in [100,500,1500]:
        cases.append((f'ext_rgb_c{cap}',f'''RGB passive path; ideal 5V pulses, not WS2812 chip model
VDRV DRIVE 0 PULSE(0 5 1u 1n 1n 350n 1250n)
R40 DRIVE DATA 220
R42 DATA 0 100k
CLINE DATA 0 {cap}p
''',['v(DRIVE)','v(DATA)'],10e-6,
            ['meas tran tr_10_90 TRIG v(DATA) VAL=.5 RISE=1 TARG v(DATA) VAL=4.5 RISE=1',
             'meas tran high_70_width TRIG v(DATA) VAL=3.5 RISE=1 TARG v(DATA) VAL=3.5 FALL=1'],
            dict(line_cap_pf=cap,series_ohm=220,pulldown_ohm=100000,
                 note='Synthetic pulse only; source ideal, LED threshold/timing and TXU0101 not modeled.')))
    for rate in [500000,1000000]:
        for cap in [100,500,1500]:
            for drive in [15,80]:
                period=1/rate
                cases.append((f'pair_bus_{rate}_c{cap}_r{drive}',f'''BODY6 + EXT4 bus resistor/capacitor fixture
VBIAS BIAS 0 3.0
R42 BIAS BODY 1000
RBODY_SERIES BODY HEAD 47
CCABLE1 BODY 0 {cap/2}p
CCABLE2 HEAD 0 {cap/2}p
CESD_BODY BODY 0 200p
CESD_HEAD HEAD 0 200p
VBDRV BDRV 0 PULSE(0 3.3 1u 2n 2n {period/2} {period})
RBDRV BDRV BBUF {drive}
R40 BBUF BSW 33
SB BSW BODY BOE 0 SWMOD
VBOE BOE 0 PWL(0 0 999n 0 1u 3.3 6u 3.3 6.001u 0 16u 0)
VHDRV HDRV 0 PULSE(0 3.3 8u 2n 2n {period/2} {period})
RHDRV HDRV HBUF {drive}
R21 HBUF HSW 47
SH HSW HEAD HOE 0 SWMOD
VHOE HOE 0 PWL(0 0 7.999u 0 8u 3.3 14u 3.3 14.001u 0 16u 0)
.model SWMOD SW(Ron=.01 Roff=1e12 Vt=1.65 Vh=0)
''',['v(BODY)','v(HEAD)','v(BOE)','v(HOE)'],16e-6,
                    ['meas tran idle_body FIND v(BODY) AT=7.9u',
                     f'meas tran head_rx_low FIND v(HEAD) AT={1e-6+period*.9}',
                     f'meas tran body_rx_low FIND v(BODY) AT={8e-6+period*.9}'],
                    dict(bit_rate=rate,line_cap_pf=cap,driver_ohm=drive,esd_each_pf=200,
                         bias_v=3.0,turnaround_gap_us=2,
                         note='Ideal push-pull/OE, diode replaced by assumed 3.0V bias; no stubs/servo input/SI extraction.')))
    rows=[]
    for name, body_text, vectors, stop, measures, assumptions in cases:
        dat=ROOT/'waveforms'/(name+'.dat')
        if dat.exists(): dat.unlink()
        text=body_text+f'''
.control
set numdgt=15
set wr_singlescale
set wr_vecnames
tran 1n {stop} 0 1n
{chr(10).join(measures)}
wrdata waveforms/{name}.dat {' '.join(vectors)}
quit
.endc
.end
'''
        deck=ROOT/'netlists'/(name+'.cir');deck.write_text(text)
        row,log=command(name,[exe,'-b',deck],env=env,timeout=30)
        measurements={m[1]:float(m[2]) for m in re.finditer(
            r'^\s*(\w+)\s*=\s*([+-]?[\d.]+(?:e[+-]?\d+)?)',log,re.M|re.I)}
        errors=[line for line in log.splitlines() if re.search(r'error|failed|aborted|timestep too small',line,re.I)]
        first=last=None;count=0
        if dat.exists():
            with dat.open() as f:
                next(f)
                for line in f:
                    values=line.split()
                    if first is None:first=float(values[0])
                    last=float(values[0]);count+=1
        complete=row['exit_code']==0 and count>0 and abs(last-stop)<1e-12
        row.update(status='COMPLETE_SENSITIVITY_ONLY' if complete else 'INCOMPLETE',
                   assumptions=assumptions,measurements=measurements,measurement_errors=errors,
                   sample_count=count,last_time=last,full_window=complete,
                   deck_sha256=sha(deck),data_sha256=sha(dat) if dat.exists() else None,
                   hardware_function_pass=False)
        rows.append(row)
    save('extension_sensitivity.json',rows)
    save('extension_sensitivity_scope.json',dict(cases=len(rows),
         note='Includes current resistor network only. Neither six-layer nor four-layer distributed copper/ground return extracted. Not evidence of four-layer SI/EMI or real peripherals.'))


if __name__=='__main__':
    main()
