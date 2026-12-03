# -*- coding: utf-8 -*-
"""Всички Wokwi тестове на едно място. Създава cases/<име>/ (diagram.json, wokwi.toml, nvs.csv, test.yaml) и cases/list.tsv.
Пуска се от build.sh. Колони в list.tsv: име, приложение, вариант на образа, таймаут (симулирани ms), следене на паметта."""
import io
import json
import os
import shutil

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'cases')
KEY = '00112233445566778899aabbccddeeff'
BOARD = {"type": "board-esp32-s3-devkitc-1", "id": "esp", "top": 0, "left": 0,
         "attrs": {"serialInterface": "USB_SERIAL_JTAG", "flashSize": "4"}}


def radio(role, **attrs):
    a = {"role": str(role)}
    a.update({k: str(v) for k, v in attrs.items()})
    part = {"type": "chip-sx1262", "id": "radio", "top": 40, "left": 200, "attrs": a}
    wires = [("VCC", "3V3.1"), ("GND", "GND.1"), ("SCK", "12"), ("MOSI", "11"), ("MISO", "13"), ("NSS", "38"),
             ("RST", "39"), ("BUSY", "40"), ("DIO1", "21")]
    return [part], [["radio:" + a, "esp:" + b, "green", []] for a, b in wires], ['sx1262']


def sht(ident, sda, scl, temp, hum, left):
    part = {"type": "chip-sht31", "id": ident, "top": -120, "left": left, "attrs": {"temp": str(temp), "humidity": str(hum)}}
    return [part], [[ident + ":VCC", "esp:3V3.1", "red", []], [ident + ":GND", "esp:GND.1", "black", []],
                    [ident + ":SDA", "esp:%d" % sda, "blue", []], [ident + ":SCL", "esp:%d" % scl, "yellow", []]], ['sht31']


def sensors():
    return join(sht('soil', 15, 16, 25.0, 50.0, -60), sht('air', 17, 18, 21.5, 60.0, 60))


def leds():
    parts, wires = [], []
    for ident, pin, left in (("ledV01", 1, -90), ("ledP01", 2, -50)):
        parts.append({"type": "wokwi-led", "id": ident, "top": -60, "left": left, "attrs": {"color": "green"}})
        wires += [["esp:%d" % pin, ident + ":A", "green", []], [ident + ":C", "esp:GND.1", "black", []]]
    return parts, wires, []


def battery(mv):
    """Потенциометър на входа на делителя (GPIO10): на пина е половината от напрежението на батерията."""
    value = int(round(mv / 2.0 / 3300.0 * 1023))
    part = {"type": "wokwi-potentiometer", "id": "bat", "top": 150, "left": 0, "attrs": {"value": str(value)}}
    return [part], [["bat:VCC", "esp:3V3.1", "red", []], ["bat:GND", "esp:GND.1", "black", []], ["bat:SIG", "esp:10", "blue", []]], []


def join(*groups):
    parts, wires, chips = [], [], []
    for p, w, c in groups:
        parts += p
        wires += w
        chips += [x for x in c if x not in chips]
    return parts, wires, chips


def base(mid, freq=433000000):
    return [('id', 'string', mid), ('key', 'hex2bin', KEY), ('freq', 'u32', freq), ('sf', 'u8', 7), ('bw', 'u32', 125000)]


CONSUMERS = [('nc', 'u8', 2), ('c0i', 'string', 'V01'), ('c0p', 'u8', 1), ('c1i', 'string', 'P01'), ('c1p', 'u8', 2)]
BAT = [('bat', 'u8', 1)]


def net(ssid='Wokwi-GUEST'):
    return [('wssid', 'string', ssid), ('wpass', 'string', ''), ('mqip', 'string', '192.0.2.1'), ('mqport', 'string', '1883')]


def wait(text):
    return {'wait-serial': text}


def delay(t):
    return {'delay': t}


def pin(p, v):
    return {'expect-pin': {'part-id': 'esp', 'name': str(p), 'value': v}}


LIST = []


def case(name, app, hw, nvs, steps, image='sleep', timeout=20000, heap=False):
    parts, wires, chips = hw
    d = os.path.join(OUT, name)
    os.makedirs(os.path.join(d, 'out'), exist_ok=True)

    def put(n, text):
        io.open(os.path.join(d, n), 'w', encoding='utf-8', newline='\n').write(text)

    put('diagram.json', json.dumps({"version": 1, "author": "AgroMonitor", "editor": "wokwi", "parts": [BOARD] + parts,
                                    "connections": wires, "dependencies": {}}, indent=1))
    toml = "[wokwi]\nversion = 1\nfirmware = 'out/flash.bin'\n"
    if heap:        # с --elf симулаторът зарежда ELF-а вместо пълния образ (и NVS липсва), затова ELF-ът е тук
        toml = toml.replace("[wokwi]", "[wokwi]\nelf = 'out/app.elf'")
    for c in chips:
        toml +="\n[[chip]]\nname = '%s'\nbinary = 'out/%s.chip.wasm'\n" % (c, c)
    put('wokwi.toml', toml)
    if nvs:
        rows = ['key,type,encoding,value', 'cfg,namespace,,'] + ['%s,data,%s,%s' % (k, kind, v) for k, kind, v in nvs]
        put('nvs.csv', '\n'.join(rows) + '\n')
    elif os.path.exists(os.path.join(d, 'nvs.csv')):
        os.remove(os.path.join(d, 'nvs.csv'))
    put('test.yaml', json.dumps({'name': name, 'version': 1, 'steps': steps}, ensure_ascii=False, indent=1))   # JSON е валиден YAML
    LIST.append('%s %s %s %d %d' % (name, app, image, timeout, 1 if heap else 0))


NONE = ([], [], [])
EXEC_STEPS = [wait('Executor modul'), wait('[RX STATE_RESP_ACK]'),
              wait('[TX ACK] V01'), pin(1, 1), pin(2, 0), wait('[TX ACK] P01'), pin(2, 1), wait('[TX ACK] V01'), pin(1, 0),
              wait('[TX NACK] XXX'), wait('[RX STATE_REQ]'), wait('[TX STATE_RESP]'), delay('1500ms')]
REP_STEPS = [wait('Repeater modul'), wait('[TX FORWARD]'), wait('[RX] дублиран пакет'), delay('11000ms')]   # + 64 B и 65 B
GW_STEPS = [wait('Gateway готов'), wait('topic=sensors'), wait('дублиран sensor пакет'), wait('невалиден MAC'),
            wait('[HB EXEC] E007'), wait('[HB REPEATER] R001'), delay('2000ms')]
EW_STEPS = [wait('Executor (Wi-Fi/MQTT) готов'), pin(1, 0), pin(2, 0), wait('свързан, има IP'), delay('3000ms')]

# ---------------- основните ----------------
bad_line = 'CFG:{"id":"E007","consumers":[{"id":"V01","pin":"99"}]}\n'
good_line = ('CFG:{"id":"E007","freq":"433000000","sf":"7","bw":"125000","key":"%s",'
             '"consumers":[{"id":"V01","pin":"1"},{"id":"P01","pin":"2"}]}\n' % KEY)
steps = [wait('READY'), {'write-serial': bad_line}, wait('NACK:'), delay('200ms')]
for i in range(0, len(good_line), 40):          # на парчета: write-serial на Wokwi губи дълъг ред, пратен наведнъж
    steps += ([delay('100ms')] if i else []) + [{'write-serial': good_line[i:i + 40]}]
case('config', 'config', NONE, None, steps + [wait('ACK'), delay('500ms')])
case('sensor', 'sensor', join(radio(1), sensors()), base('S001'), [wait('TX S_ID=S001'), delay('1500ms')])
case('executor', 'executor', join(radio(0), leds()), base('E007') + CONSUMERS, EXEC_STEPS, image='nosleep')
case('executor_sleep', 'executor', join(radio(0), leds()), base('E007') + CONSUMERS, EXEC_STEPS)
case('repeater', 'repeater', radio(2), base('R001', 434000000) + [('freqtx', 'u32', 433000000)], REP_STEPS, image='nosleep')
case('repeater_sleep', 'repeater', radio(2), base('R001', 434000000) + [('freqtx', 'u32', 433000000)], REP_STEPS)
case('gateway', 'gateway', radio(3), base('G001') + net(), GW_STEPS)
case('executor_wifi', 'executor_wifi', leds(), [('id', 'string', 'E010')] + CONSUMERS + net(), EW_STEPS)

# ---------------- датчици ----------------
case('sensor_no_air', 'sensor', join(radio(1, noair=1), sht('soil', 15, 16, 25.0, 50.0, -60)), base('S001'),
     [wait('SHT31 (въздух) - няма данни'), wait('A_T=-32768'), delay('500ms')])

# ---------------- батерия ----------------
case('sensor_battery_ok', 'sensor', join(radio(1, batmv=4000), sensors(), battery(3500)), base('S001') + BAT,
     [wait('TX S_ID=S001'), delay('1500ms')])
case('sensor_battery_low', 'sensor', join(radio(1, batmv=3205, lowbat=1), sensors(), battery(2800)), base('S001') + BAT,
     [wait('ниска батерия'), wait('TX S_ID=S001'), delay('1500ms')])
case('executor_battery_low', 'executor', join(radio(0), leds(), battery(2800)), base('E007') + CONSUMERS + BAT,
     [wait('ниска батерия'), pin(1, 0), pin(2, 0), pin(9, 0), delay('1000ms')], image='nosleep')

# ---------------- натоварване ----------------
case('gateway_burst', 'gateway', radio(4), base('G001') + net(), [wait('Gateway готов'), delay('12000ms')])

# ---------------- мъртъв радио чип ----------------
case('sensor_dead_radio', 'sensor', join(radio(1, dead=1), sensors()), base('S001'),
     [wait('радиото не стартира след 5 опита'), wait('пропускам този цикъл'), delay('500ms')], timeout=40000)
case('executor_dead_radio', 'executor', join(radio(0, dead=1), leds()), base('E007') + CONSUMERS,
     [wait('радиото не стартира'), wait('task_wdt'), wait('rst:')], image='nosleep', timeout=135000)

# ---------------- грешна Wi-Fi мрежа ----------------
case('executor_wifi_no_network', 'executor_wifi', leds(), [('id', 'string', 'E010')] + CONSUMERS + net('NoSuchNet'),
     [wait('следващ опит след'), pin(1, 0), pin(2, 0), wait('РЕСТАРТ'), wait('rst:')], timeout=135000)

# ---------------- стек и свободна памет (образи с AGRO_STACK_PROBE=1) ----------------
case('executor_stack', 'executor', join(radio(0), leds()), base('E007') + CONSUMERS, EXEC_STEPS, image='probe', heap=True)
case('repeater_stack', 'repeater', radio(2), base('R001', 434000000) + [('freqtx', 'u32', 433000000)], REP_STEPS,
     image='probe', heap=True)
case('gateway_stack', 'gateway', radio(4), base('G001') + net(), [wait('Gateway готов'), delay('12000ms')],
     image='probe', heap=True)
case('executor_wifi_stack', 'executor_wifi', leds(), [('id', 'string', 'E010')] + CONSUMERS + net(), EW_STEPS,
     image='probe', heap=True)


# ---------------- AVR (ATmega328P 8 MHz на платка Uno): истинският .hex, радио SX127x ----------------
UNO = {"type": "wokwi-arduino-uno", "id": "uno", "top": 0, "left": 0, "attrs": {"frequency": "8m"}}


def avr_radio(role, skip=0):
    part = {"type": "chip-sx127x", "id": "radio", "top": -40, "left": 320, "attrs": {"role": str(role), "skip": str(skip), "fast": "1"}}
    wires = [("VCC", "5V"), ("GND", "GND.1"), ("SCK", "13"), ("MOSI", "11"), ("MISO", "12"), ("NSS", "10"), ("RST", "9"), ("DIO0", "2")]
    return [part], [["radio:" + a, "uno:" + b, "green", []] for a, b in wires], ['sx127x']


def avr_sensors():
    soil = {"type": "chip-sht31", "id": "soil", "top": -160, "left": 0, "attrs": {"temp": "25.0", "humidity": "50.0"}}
    air = {"type": "chip-sht31", "id": "air", "top": -160, "left": 120, "attrs": {"temp": "21.5", "humidity": "60.0", "sht21": "1"}}
    wires = []
    for i in ("soil", "air"):
        wires += [[i + ":VCC", "uno:5V", "red", []], [i + ":GND", "uno:GND.1", "black", []],
                  [i + ":SDA", "uno:A4", "blue", []], [i + ":SCL", "uno:A5", "yellow", []]]
    return [soil, air], wires, ['sht31']


def avr_leds():
    parts, wires = [], []
    for ident, p, left in (("ledV01", 5, -90), ("ledP01", 6, -50)):
        parts.append({"type": "wokwi-led", "id": ident, "top": -60, "left": left, "attrs": {"color": "green"}})
        wires += [["uno:%d" % p, ident + ":A", "green", []], [ident + ":C", "uno:GND.1", "black", []]]
    return parts, wires, []


def eeprom(mid, fields):
    """Тестовите настройки в EEPROM на адресите от config_storage.h. fields: [(адрес, байтове)]."""
    data = [(0, mid.encode().ljust(6, b'\0'))] + fields + [(75, bytes.fromhex(KEY)), (95, bytes([7, 1]))]
    body = ''.join('  { static const uint8_t d[] = {%s}; for (uint8_t i = 0; i < sizeof(d); i++) eeprom_update_byte((uint8_t *)(%d + i), d[i]); }\n'
                   % (', '.join(str(x) for x in b), a) for a, b in data)
    return ('// само за симулацията: записва настройките в EEPROM преди setup() (скечът не се пипа)\n'
            '#include <avr/eeprom.h>\n#include <stdint.h>\n\n'
            '__attribute__((constructor, used)) static void agroPreload(void) {\n' + body + '}\n')


def u32(v):
    return v.to_bytes(4, 'little')


def avr_case(name, sketch, hw, preload, steps, timeout=12000):
    parts, wires, chips = hw
    d = os.path.join(OUT, name)
    os.makedirs(os.path.join(d, 'out'), exist_ok=True)

    def put(n, text):
        io.open(os.path.join(d, n), 'w', encoding='utf-8', newline='\n').write(text)

    put('diagram.json', json.dumps({"version": 1, "author": "AgroMonitor", "editor": "wokwi", "parts": [UNO] + parts,
                                    "connections": wires + [["uno:1", "$serialMonitor:RX", "", []], ["uno:0", "$serialMonitor:TX", "", []]],
                                    "dependencies": {}}, indent=1))
    toml = "[wokwi]\nversion = 1\nfirmware = 'out/fw.hex'\n"
    for chip in chips:
        toml += "\n[[chip]]\nname = '%s'\nbinary = 'out/%s.chip.wasm'\n" % (chip, chip)
    put('wokwi.toml', toml)
    put('eeprom_preload.cpp', preload)
    put('test.yaml', json.dumps({'name': name, 'version': 1, 'steps': steps}, ensure_ascii=False, indent=1))
    LIST.append('%s %s avr %d 0' % (name, sketch, timeout))


def upin(p, v):
    return {'expect-pin': {'part-id': 'uno', 'name': str(p), 'value': v}}


avr_case('avr_sensor', 'sensor', join(avr_radio(1), avr_sensors()), eeprom('S001', [(67, u32(433000000))]),
         [wait('(wire 22 B)'), delay('300ms')])
avr_case('avr_executor', 'executor', join(avr_radio(0), avr_leds()),
         eeprom('E007', [(6, bytes([2])), (7, b'V01\x005\x00'), (13, b'P01\x006\x00'), (67, u32(433000000))]),
         [wait('Executor modul'), wait('[RX STATE_RESP_ACK]'),
          wait('[TX ACK] V01'), upin(5, 1), upin(6, 0), wait('[TX ACK] P01'), upin(6, 1), wait('[TX ACK] V01'), upin(5, 0),
          wait('[TX NACK] XXX'), wait('[RX STATE_REQ]'), wait('[TX STATE_RESP]'), delay('1500ms')])
avr_case('avr_executor_nack', 'executor', join(avr_radio(0, skip=3), avr_leds()),
         eeprom('E007', [(6, bytes([2])), (7, b'V01\x005\x00'), (13, b'P01\x006\x00'), (67, u32(433000000))]),
         [wait('[TX NACK] XXX'), wait('[RX STATE_REQ]'), wait('[TX STATE_RESP]'), delay('300ms')])
avr_case('avr_repeater', 'repeater', avr_radio(2), eeprom('R001', [(67, u32(434000000)), (71, u32(433000000))]),
         [wait('Repeater modul'), wait('[TX FORWARD]'), wait('[RX] дублиран пакет'), delay('3600ms')])

io.open(os.path.join(OUT, 'list.tsv'), 'w', encoding='utf-8', newline='\n').write('\n'.join(LIST) + '\n')
print('%d теста' % len(LIST))
