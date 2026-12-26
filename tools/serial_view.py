"""Loopback-only ESP32-S3 serial viewer. No serial writes or data files."""
import argparse
import collections
import json
import os
from pathlib import Path
import re
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import serial

PAGE = Path(__file__).resolve().parents[1] / 'web' / 'serial.html'
FIELDS = ('online', 'red', 'ir', 'bpm', 'spo2', 'ecg', 'leads')
lock = threading.Lock()
rows = collections.deque(maxlen=6500)
state = dict(port='', status='等待串口', gateway='', sensor='', alarm=None)

def parse(line, now):
    line = re.sub(r'\x1b\[[\d;]*m', '', line).strip()
    if 'ESP-ROM:' in line:
        rows.clear()
        state.update(gateway='', sensor='', alarm=None)
    if m := re.search(r'Registered gateway: ([\da-fA-F:]{17})', line):
        state['gateway'] = m[1].upper()
    if m := re.search(r'Alarm flags=(\d+)', line):
        state['alarm'] = int(m[1])
    if 'MAX30102:' in line:
        if 'Bus stuck:' in line or 'probe 0x57:' in line or 'PART_ID=' in line or 'retry in' in line:
            if not ('retry in' in line and state['sensor']):
                state['sensor'] = line.split('MAX30102:')[-1].strip()
    if 'physio:' not in line:
        return
    values = dict(re.findall(r'(\w+)=(-?\d+)', line))
    if not all(k in values for k in FIELDS):
        return
    row = {k:int(values[k]) for k in FIELDS}
    for k in ('tx','wave','paired'):
        if k in values:
            row[k]=int(values[k])
    if row['ecg'] < 0 or row['leads']:
        row['ecg'] = None
    if not (row['red'] or row['ir']):
        row['red'] = row['ir'] = None
    else:
        state['sensor'] = '收到光学原始数据'
    for k in ('bpm','spo2'):
        if not row[k]:
            row[k] = None
    rows.append(dict(t=now, **row))
    while rows and now-rows[0]['t']>60000:
        rows.popleft()

def clock():
    return round(time.monotonic()*1000)

def reader(port):
    while True:
        try:
            with serial.Serial(None,115200,timeout=.5,exclusive=True) as s:
                s.dtr = s.rts = False
                s.port = port
                s.open()
                with lock:
                    rows.clear()
                    state.update(port=os.path.realpath(port), status='已连接', sensor='', gateway='', alarm=None)
                while True:
                    line = s.readline(512)
                    if line:
                        with lock:
                            parse(line.decode(errors='replace'),clock())
        except (OSError,serial.SerialException) as err:
            with lock:
                state.update(status='串口不可用 · '+str(err),gateway='',alarm=None)
            time.sleep(2)

class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.headers.get('Host') not in ('127.0.0.1:8765','localhost:8765'):
            return self.send_error(403)
        if self.path=='/':
            data,kind = PAGE.read_bytes(),'text/html'
        elif self.path=='/data':
            with lock:
                payload=dict(state,now=clock(),rows=list(rows))
            data,kind=json.dumps(payload,ensure_ascii=False).encode(),'application/json'
        else:
            return self.send_error(404)
        self.send_response(200)
        self.send_header('Cache-Control','no-store')
        self.send_header('Content-Type',kind+'; charset=utf-8')
        self.send_header('Content-Length',str(len(data)))
        self.send_header('Cross-Origin-Resource-Policy','same-origin')
        self.end_headers()
        self.wfile.write(data)

    def log_message(self,*args):
        pass

if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('port')
    args=ap.parse_args()
    server=ThreadingHTTPServer(('127.0.0.1',8765),Handler)
    threading.Thread(target=reader,args=(args.port,),daemon=True).start()
    print('http://127.0.0.1:8765/',flush=True)
    server.serve_forever()
