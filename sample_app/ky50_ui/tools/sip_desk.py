#!/usr/bin/env python3
"""KY50 direct SIP test handset. Python 3.8-3.12, ffplay, PulseAudio, GTK 3.
No files are recorded. --test-wav is an explicit, noninteractive bench mode
which decodes to a null sink and never opens a desktop mic or speaker.
"""
import argparse
import audioop
import os
import re
import secrets
import select
import socket
import struct
import subprocess as sp
import time
import threading
import wave
from pathlib import Path

clock = time.monotonic
START = b'\0\0\0\1'


def udp(host, port):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind((host, port))
    return sock


def message(packet):
    text, _, body = packet.decode('ascii', 'replace').partition('\r\n\r\n')
    lines = text.split('\r\n')
    fields = {}
    for line in lines[1:]:
        name, _, value = line.partition(':')
        fields[name.lower()] = value.strip()
    return lines[0].split(' ')[0], fields, body


def reply(sock, dst, h, code, tag, body=''):
    value = h['to']
    if ';tag=' not in value:
        value += ';tag=' + tag
    host, port = sock.getsockname()
    extra = 'Content-Type: application/sdp\r\n' if body else ''
    text = (f'SIP/2.0 {code}\r\nVia: {h["via"]}\r\nFrom: {h["from"]}\r\nTo: {value}\r\n'
            f'Call-ID: {h["call-id"]}\r\nCSeq: {h["cseq"]}\r\n'
            f'Contact: <sip:1001@{host}:{port}>\r\n{extra}Content-Length: {len(body)}\r\n\r\n{body}')
    sock.sendto(text.encode(), dst)


def finish(p):
    if p and p.poll() is None:
        p.terminate()
        try:
            p.wait(1)
        except sp.TimeoutExpired:
            p.kill()
            p.wait()


class Handset:
    """Persistent controls. Pump GTK on the signalling thread, even while ringing."""
    def __init__(self, args):
        import gi
        gi.require_version('Gtk', '3.0')
        from gi.repository import Gtk
        self.gtk = Gtk
        self.closed = False
        self.window = w = Gtk.Window(title='KY50 可视对讲')
        w.set_border_width(24)
        w.set_default_size(392, 220)
        w.set_resizable(False)
        w.connect('delete-event', self.close)
        panel = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=14)
        w.add(panel)
        self.status = Gtk.Label()
        panel.add(self.status)
        panel.add(Gtk.Label(label=f'门口机  {args.board}     本机  {args.bind}'))
        panel.add(Gtk.Label(label='接听后才启用电脑麦克风和扬声器'))
        row = Gtk.Box(spacing=12, homogeneous=True)
        panel.add(row)
        self.pickup = Gtk.Button(label='接听')
        self.pickup.get_style_context().add_class('suggested-action')
        self.end = Gtk.Button(label='拒接')
        self.end.get_style_context().add_class('destructive-action')
        for btn in (self.pickup, self.end):
            btn.set_size_request(150, 48)
            row.pack_start(btn, True, True, 0)
            btn.connect('clicked', self.click)
        w.move(60, 110)
        w.show_all()
        self.update('等待门铃呼叫')

    def close(self, *_):
        self.closed = True
        return True

    def click(self, widget):
        self.answer = widget is self.pickup
        self.pickup.set_sensitive(False)

    def pump(self):
        while self.gtk.events_pending():
            self.gtk.main_iteration_do(False)
        if self.closed:
            self.answer = False

    def update(self, label, ringing=False, active=False):
        self.answer = None
        self.status.set_markup(f'<span size="x-large" weight="bold">{label}</span>')
        self.pickup.set_sensitive(ringing)
        self.end.set_label('挂断' if active else '拒接')
        self.end.set_sensitive(ringing or active)
        self.window.set_keep_above(ringing or active)
        if ringing:
            self.window.present()
            self.window.set_urgency_hint(True)
        else:
            self.window.set_urgency_hint(False)
        self.pump()


class Avc:
    """Single NALs and FU-A. Discard incomplete units on packet loss."""
    def __init__(self):
        self.next = self.stamp = None
        self.au = bytearray()
        self.good = True

    def push(self, p):
        if len(p) < 14 or p[0] != 128 or (p[1] & 127) != 96:
            return
        seq, stamp = struct.unpack_from('!HI', p, 2)
        if stamp != self.stamp:
            self.au.clear()
            self.good = True
            self.stamp = stamp
        if self.next is not None and seq != self.next:
            self.good = False
        self.next = (seq + 1) & 65535
        if not self.good or len(self.au) > 1024*1024:
            return
        if p[12] & 31 == 28:
            if p[13] & 128:
                self.au += START + bytes([(p[12] & 224) | (p[13] & 31)])
            self.au += p[14:]
        else:
            self.au += START + p[12:]
        if p[1] & 128:
            return bytes(self.au)


def desk_call(args, sip, dst, h, sdp, phone=None):
    host, port = sip.getsockname()
    tag = secrets.token_hex(8)
    test = bool(args.test_wav)
    a = re.search(r'm=audio (\d+) RTP/AVP 8(?:\s|$)', sdp)
    v = re.search(r'm=video (\d+) RTP/AVP 96(?:\s|$)', sdp)
    if not a or not 0 < int(a[1]) < 65536 or (v and not 0 < int(v[1]) < 65536):
        reply(sip, dst, h, '488 Not Acceptable Here', tag)
        return
    audio = udp(host, 25000)
    video = udp(host, 25002)
    audio.connect((dst[0], int(a[1])))
    if v:
        video.connect((dst[0], int(v[1])))
    answer = (f'v=0\r\no=desk 1 1 IN IP4 {host}\r\ns=KY50\r\nc=IN IP4 {host}\r\nt=0 0\r\n'
              'm=audio 25000 RTP/AVP 8\r\na=rtpmap:8 PCMA/8000\r\na=ptime:20\r\na=sendrecv\r\n')
    if v:
        answer += ('m=video 25002 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\n'
                   'a=fmtp:96 packetization-mode=1;profile-level-id=42e01f\r\na=recvonly\r\n')
    clip = b''
    if test:
        with wave.open(str(args.test_wav)) as f:
            if f.getnchannels() != 1 or f.getsampwidth() != 2:
                raise ValueError('Test WAV must be mono 16-bit PCM')
            clip, _ = audioop.ratecv(f.readframes(f.getframerate()*10), 2, 1, f.getframerate(), 8000, None)
    print('RING', dst, 'video', bool(v), flush=True)
    reply(sip, dst, h, '180 Ringing', tag)
    view = mic = spk = None
    avc = Avc()
    accepted = active = False
    start = last_rx = clock()
    resend = start
    rx = tx = frames = peak = 0
    stop = threading.Event()
    sender = None

    def transmit():
        # ffplay and paplay can block on their pipes. Clock RTP separately
        # so a late video frame never stalls the remote speaker.
        nonlocal tx
        seq, stamp, ssrc = struct.unpack('!HII', os.urandom(10))
        due = clock()
        pcm = bytearray()
        primed = False
        try:
            while not stop.wait(max(0, due-clock())):
                samples = bytes(320)
                if test:
                    pos = (tx % 300 - 40)*320
                    if 0 <= pos < len(clip):
                        samples = clip[pos:pos+320].ljust(320, b'\0')
                else:
                    if mic.poll() is not None:
                        print('MIC exited', flush=True)
                        return
                    pcm.extend(mic.stdout.read(4096) or b'')
                    if len(pcm) > 1600:
                        del pcm[:-640]
                    if len(pcm) >= (320 if primed else 640):
                        samples = bytes(pcm[:320])
                        del pcm[:320]
                        primed = True
                    else:
                        primed = False
                pkt = struct.pack('!BBHII', 128, 8, (seq+tx)&65535,
                                  (stamp+tx*160)&0xffffffff, ssrc)
                audio.send(pkt + audioop.lin2alaw(samples, 2), socket.MSG_DONTWAIT)
                tx += 1
                due += .020
                if clock() - due > .060:
                    due = clock()
        except OSError as e:
            if not stop.is_set():
                print('AUDIO TX', e, flush=True)
        finally:
            stop.set()

    try:
        if phone:
            phone.update('门口机来电', ringing=True)
        while True:
            t = clock()
            if phone:
                phone.pump()
            if not accepted and ((test and t-start > 1) or (phone and phone.answer is not None)):
                if phone and not phone.answer:
                    reply(sip, dst, h, '603 Decline', tag)
                    return
                accepted = True
            if not active and t-start > 32:
                return
            if accepted and not active and t >= resend:
                reply(sip, dst, h, '200 OK', tag, answer)
                resend = t+.5
            if active and (stop.is_set() or t-start > args.seconds or t-last_rx > 10 or
                           (phone and phone.answer is False) or (view and view.poll() is not None)):
                bye = (f'BYE sip:ky50@{dst[0]}:{dst[1]} SIP/2.0\r\n'
                       f'Via: SIP/2.0/UDP {host}:{port};branch=z9hG4bK{tag}\r\nMax-Forwards: 70\r\n'
                       f'From: {h["to"]};tag={tag}\r\nTo: {h["from"]}\r\nCall-ID: {h["call-id"]}\r\n'
                       'CSeq: 2 BYE\r\nContent-Length: 0\r\n\r\n')
                sip.sendto(bye.encode(), dst)
                return
            ready, _, _ = select.select([sip, audio, video], [], [], .005 if active else .05)
            if sip in ready:
                data, source = sip.recvfrom(8192)
                cmd, fields, _ = message(data)
                if source != dst or fields.get('call-id') != h['call-id']:
                    continue
                if cmd == 'CANCEL' and not accepted:
                    reply(sip, dst, fields, '200 OK', tag)
                    reply(sip, dst, h, '487 Request Terminated', tag)
                    return
                if cmd == 'BYE':
                    reply(sip, dst, fields, '200 OK', tag)
                    return
                if cmd == 'ACK' and accepted and not active and ';tag='+tag in fields.get('to', ''):
                    print('CONNECTED', flush=True)
                    if v:
                        common = ['-loglevel','error','-probesize','4096','-analyzeduration','0','-f','h264','-i','pipe:0']
                        cmdline = (['ffmpeg','-nostdin','-progress','pipe:1']+common+['-f','null','-'] if test else
                                   ['ffplay','-flags','low_delay','-framedrop','-window_title','KY50','-x','405','-y','720']+common)
                        view = sp.Popen(cmdline, stdin=sp.PIPE, stdout=sp.PIPE if test else sp.DEVNULL)
                    if not test:
                        pulse = ['--raw','--rate=8000','--channels=1','--format=s16le','--latency-msec=40']
                        mic = sp.Popen(['parec', '--process-time-msec=10']+pulse, stdout=sp.PIPE, bufsize=0)
                        os.set_blocking(mic.stdout.fileno(), False)
                        spk = sp.Popen(['paplay']+pulse, stdin=sp.PIPE, bufsize=0)
                        phone.update('视频通话中' if v else '语音通话中', active=True)
                    active = True
                    start = last_rx = clock()
                    sender = threading.Thread(target=transmit, name='PCMA')
                    sender.start()
            if audio in ready:
                p = audio.recv(2048)
                if active and len(p)==172 and p[0]==128 and p[1]&127==8:
                    samples = audioop.alaw2lin(p[12:], 2)
                    peak = max(peak,audioop.max(samples, 2))
                    if spk:
                        spk.stdin.write(samples)
                    rx += 1
                    last_rx = clock()
            if video in ready:
                p = video.recv(2048)
                if active and view:
                    frame = avc.push(p)
                    if frame:
                        view.stdin.write(frame)
                        view.stdin.flush()
                        frames += 1
    finally:
        stop.set()
        if sender and sender.ident is not None:
            sender.join()
        audio.close()
        video.close()
        for proc in [mic, spk]:
            finish(proc)
        if view and test:
            try:
                progress, _ = view.communicate(timeout=4)
                counts = re.findall(rb'^frame=(\d+)',progress,re.M)
                print('DECODED', int(counts[-1]) if counts else 0, 'ffmpeg_rc',view.returncode)
            except sp.TimeoutExpired:
                finish(view)
        else:
            finish(view)
        if phone:
            phone.update('通话结束，等待门铃呼叫' if active else '未接通，等待门铃呼叫')
        print('FINISHED audio_rx',rx,'audio_tx',tx,'mic_peak',peak,'video_units',frames,flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bind', required=True)
    parser.add_argument('--board', required=True)
    parser.add_argument('--port', type=int, default=5060, choices=range(1,65536), metavar='1..65535',
                        help='local SIP UDP port, default 5060')
    parser.add_argument('--seconds', type=int, default=175, choices=range(1,181), metavar='1..180')
    parser.add_argument('--test-wav', type=Path, help='auto-answer without PC mic/speakers, play WAV to board')
    parser.add_argument('--once', action='store_true')
    args = parser.parse_args()
    with udp(args.bind,args.port) as sip:
        phone = None if args.test_wav else Handset(args)
        print('LISTEN',sip.getsockname(),'peer',args.board,flush=True)
        while True:
            if phone:
                phone.pump()
                if phone.closed:
                    break
                if not select.select([sip], [], [], .05)[0]:
                    continue
            data, src = sip.recvfrom(8192)
            if src != (args.board,5060):
                continue
            cmd, h, body = message(data)
            if cmd!='INVITE' or not all(k in h for k in ('via','to','from','cseq','call-id')):
                continue
            try:
                desk_call(args,sip,src,h,body,phone)
            except (OSError,ValueError,KeyError) as e:
                print('CALL ERROR', e,flush=True)
            if args.once:
                break


if __name__ == '__main__':
    main()
