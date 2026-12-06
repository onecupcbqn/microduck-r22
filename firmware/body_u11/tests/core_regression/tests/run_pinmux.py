from support import *
import xml.etree.ElementTree as E,hashlib
checks=[]
def ok(v,name,detail=None):
    checks.append(dict(name=name,passed=bool(v),detail=detail));print(('PASS ' if v else 'FAIL ')+name,detail or '')
cmd=['gcc','-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-int-to-pointer-cast','-shared','-fPIC','-fsanitize=undefined','-DC011_HOST_TEST','-I'+str(ROOT/'candidates'),'-I'+str(ROOT/'inputs/vendor'),str(ROOT/'candidates/c011_pinmux.c'),str(ROOT/'tests/pinmux_fixture.c'),'-o',str(ROOT/'build/pinmux.so')]
p=subprocess.run(cmd,capture_output=True,text=True)
if p.returncode:raise RuntimeError(p.stderr)
h=C.CDLL(str(ROOT/'build/pinmux.so'));h.pin_register.argtypes=[C.c_uint,C.c_uint];h.pin_register.restype=C.c_uint
h.pin_reset(0);valid=h.pin_apply(1)
ok(valid and not h.pin_errors() and h.pin_writes()>0,'cold-entry register writes respect OE-low/remap/open-drain ordering')
reg=lambda port,n:h.pin_register(port,n)
ok((h.pin_remap()&24)==24 and (reg(0,5)>>4)&255==17 and (reg(0,0)>>18)&15==10,'pads14/15 remap to PA9/PA10 USART1 AF1')
ok((reg(0,0)>>16)&3==1 and not reg(0,3)&256,'PA8 bus OE is driven inactive only after latch reset')
ok((reg(1,0)>>12)&15==10 and (reg(1,1)&192)==192 and (reg(1,4)>>24)==0x66 and (reg(1,2)>>12)&15==0,'PB6/PB7 AF6 open-drain with external pull policy')
ok(all((reg(0,0)>>(2*p))&3==3 for p in [0,1,2,6]) and (reg(0,0)>>6)&3==0 and (reg(2,0)>>28)&15==0,'ADC pins are analog; key/dual-IMU IRQ pins are inputs')
ok(h.pin_preserved(),'power KILL/PWM/BOOST modes, SWD, HSI divider and unrelated SYSCFG bits are preserved')
for fault in range(1,8):
    h.pin_reset(fault);ok(not h.pin_apply(1) and not h.pin_writes(),f'unsafe/active peripheral context{fault} refuses all writes')
h.pin_reset(0);ok(not h.pin_apply(0) and not h.pin_writes() and not h.pin_null(),'missing cold-entry qualification or register bank refuses configuration')

# Independently transcribed functional choices from ST DS13866 Rev5 tables12/13/15.
# This is a curated fact map verified online, not a locally frozen copy of the PDF.
pins=[
 (1,['PC15'],'IMU_GYR_INT','GPIO/EXTI15',None),(2,['VDD'],'BODY_3V3','supply',None),(3,['VSS'],'GND','ground',None),
 (4,['PF2'],'NRST','NRST',None),(5,['PA0'],'BAT_ADC','ADC_IN0',None),(6,['PA1'],'SERVO_V_ADC','ADC_IN1',None),
 (7,['PA2'],'CURRENT_ADC','ADC_IN2',None),(8,['PA3'],'KEY_IRQ_N','GPIO/EXTI3',None),(9,['PA4'],'POWER_KILL','GPIO',None),
 (10,['PA5'],'VOLTAGE_PWM','TIM1_CH1',5),(11,['PA6'],'TEMP_ADC','ADC_IN6',None),(12,['PA7'],'BOOST_EN','GPIO',None),
 (13,['PA8'],'TX_ENABLE','GPIO',None),(14,['PA9','PA11'],'SERVO_TX','USART1_TX remap PA9',1),
 (15,['PA10','PA12'],'SERVO_RX','USART1_RX remap PA10',1),(16,['PA13'],'SWDIO','SWDIO',0),(17,['PA14'],'SWCLK','SWCLK',0),
 (18,['PB6'],'I2C_SCL','I2C1_SCL',6),(19,['PB7'],'I2C_SDA','I2C1_SDA',6),(20,['PC14'],'IMU_ACC_INT','GPIO/EXTI14',None)]
xml=Path('/home/ubuntu/.t3/projects/project/microduck/dual_board_validation_20261111/results/body6.xml');tree=E.parse(xml).getroot();nodes={}
for net in tree.find('nets'):
    for node in net.findall('node'):
        if node.attrib.get('ref')=='U11':nodes[int(node.attrib['pin'])]=dict(net=net.attrib['name'].lstrip('/'),function=node.attrib['pinfunction'].split('_')[0])
rows=[]
for pin,aliases,net,function,af in pins:
    actual=nodes[pin];same=actual['net']==net and set(actual['function'].split('/'))<=set(aliases)
    rows.append(dict(pin=pin,net=net,board_pin=actual['function'],selected_function=function,af=af,match=same))
ok(len(nodes)==20 and all(row['match'] for row in rows),'all20 U11 physical nets/pin aliases match independent official UFQFPN20 capability map')
result=dict(checks=checks,passed=sum(x['passed'] for x in checks),total=len(checks),pins=rows,command=cmd,
    vendor_definitions='ST cmsis-device-c0 commit bcc8d94fecb767d1afb53d8c12a8f87ebeb503a2 plus ARM CMSIS5.9.0; hashes in evidence/vendor_sources.json',
    source=dict(url='https://www.st.com/resource/en/datasheet/stm32c011f4.pdf',revision='DS13866 Rev5 February2026',pages=[28,29,30,31,32],local_pdf_frozen=False,method='official web PDF inspected; curated bare pin/AF facts, actual vendor register definitions downloaded and frozen'),
    board_netlist_sha256=hashlib.sha256(xml.read_bytes()).hexdigest(),
    scope='actual C pinmux writes against vendor register types in host model and independent net/pin capability audit. UART/I2C/ADC/PWM clocks/timing/IRQs/Flash/physical behavior not qualified; power control pins deliberately untouched.')
(ROOT/'results/pinmux.json').write_text(json.dumps(result,ensure_ascii=False,indent=2));raise SystemExit(result['passed']!=result['total'])
