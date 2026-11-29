#!/usr/bin/env python3
"""Builds media/test/fixtures/ads from local captures of Twitch ad breaks.

    make-ad-fixtures.py <captures folder> <output folder>

The captures are a folder per channel, each with playlists/<rung>/NNNNN-<time>.m3u8 (every changed
media playlist, in order) and segments/<rung>/<sequence>.ts|.mp4 plus init-N.mp4. They stay out of
the repo. What comes out keeps their structure and timing and none of their content:

- Pictures are flat gray, hand-built H.264: I16x16 macroblocks with no residual for an IDR, all
  skipped macroblocks for P and B. Each keeps the captured access unit's NAL types, nal_ref_idc,
  slice type, slice starts, PTS and DTS. SPS and SPS-derived fields come from the captured SPS, so
  profile, level, refs, POC type, reorder and VUI match; PPS, SEI and slices are made here.
- Sound is frames of media/test/tone.aac at each captured AAC frame's time, holes included.
- TS keeps PIDs, PAT and PMT, stream ids, PCR, and the order PES start in; fMP4 keeps tracks,
  timescales, tfhd defaults, tfdt, trun flags, durations and composition offsets, and emsg.
- ID3 (TS PID 258, fMP4 emsg) keeps TXXX content=ad and a segmentmetadata with its values zeroed.
- Playlists keep every tag, with ids, dates and times made up, and everything that tracks or signs
  replaced by [redacted].

Each fixture drops segments to stay small, and the times after a drop move back to close the gap:
PDTs, DATERANGE starts and durations, and the media times in the same timeline. A stitched ad keeps
its first segment and its short last one, so it runs 2.235 s instead of 30.235 s.

Fixtures, and the capture each came from:
- ts-preroll: elajjaz, 720p60 rung, TS. A pre-roll: the session counts from 0, EXT-X-START at 0,
  the ad's 1920x1080 Main 4.0 with 4 refs and B-frames, the 0.235 s closing segment, the ad audio's
  one-frame holes, then 720p60 Main 3.2 live with EXT-X-TWITCH-LIVE-SEQUENCE.
- ts-midroll-source: carterefe, 1080p30 source rung, TS. A mid-roll pod of two on a rung whose
  live is 1920x1080 High 4.0, the same size as the ad: MEDIA-SEQUENCE stays on the first ad while
  the window grows, then drops back once the break is over.
- fmp4-preroll: solo, 720p60 rung, fMP4. A pre-roll with the ad's own EXT-X-MAP and live's after
  it, then the switch from session numbers to the broadcast's with no discontinuity, where the
  window steps back and the PDTs move by the ad's closing 0.235 s.

Output: <fixture>-NN.m3u8 is each fixture's NNth playlist, in the order a player polling it would
see them. Segments are <fixture>-<sequence>.ts|.mp4 and <fixture>-init-N.mp4, and a segment that
comes out the same in another fixture is written once, under the first one's name. URIs are the
file names, so the folder can be served as it is.
"""

import datetime
import hashlib
import json
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TONE = os.path.join(HERE, '..', 'tone.aac')

CREATIVE = '1000000000001'
LINE_ITEM = '2000000000001'
# Dates start here, plus the captured fraction of a second.
EPOCH = datetime.datetime(2026, 1, 1, tzinfo=datetime.timezone.utc).timestamp()

FIXTURES = [
    {
        'name': 'ts-preroll',
        'capture': 'elajjaz-20260929T162315',
        'rung': 'p-720p60',
        'keep': [0, 15, 16],
    },
    {
        'name': 'ts-midroll-source',
        'capture': 'carterefe-20260929T162628',
        'rung': 'p-chunked',
        'keep': [3823, 3824, 3839, 3840, 3855, 3857],
        'polls': (13, 50),
    },
    {
        'name': 'fmp4-preroll',
        'capture': 'solo-20260929T163047',
        'rung': 'p-720p60',
        'keep': [0, 15, 16, 35],
        # Broadcast numbers after the switch. One that has the same media as a session segment is
        # the same file, the way it was captured.
        'broadcast': [11898, 11899],
    },
]


# Bits.

class BitReader:
    def __init__(self, data):
        self.data = data
        self.at = 0

    def bit(self):
        byte = self.data[self.at >> 3]
        value = (byte >> (7 - (self.at & 7))) & 1
        self.at += 1
        return value

    def bits(self, count):
        value = 0
        for _ in range(count):
            value = value << 1 | self.bit()
        return value

    def ue(self):
        zeros = 0
        while not self.bit():
            zeros += 1
        return (1 << zeros) - 1 + self.bits(zeros)

    def se(self):
        value = self.ue()
        return (value + 1) // 2 if value & 1 else -(value // 2)


class BitWriter:
    def __init__(self):
        self.out = bytearray()
        self.current = 0
        self.count = 0

    def bits(self, value, count):
        for shift in range(count - 1, -1, -1):
            self.current = self.current << 1 | ((value >> shift) & 1)
            self.count += 1
            if self.count == 8:
                self.out.append(self.current)
                self.current = self.count = 0

    def ue(self, value):
        value += 1
        length = value.bit_length()
        self.bits(0, length - 1)
        self.bits(value, length)

    def se(self, value):
        self.ue(2 * value - 1 if value > 0 else -2 * value)

    def trailing(self):
        self.bits(1, 1)
        while self.count:
            self.bits(0, 1)
        return bytes(self.out)


def unescape(nal):
    return re.sub(b'\x00\x00\x03', b'\x00\x00', nal)


def escape(rbsp):
    out = bytearray()
    zeros = 0
    for byte in rbsp:
        if zeros >= 2 and byte <= 3:
            out.append(3)
            zeros = 0
        out.append(byte)
        zeros = zeros + 1 if byte == 0 else 0
    return bytes(out)


# H.264.

def split_annexb(data):
    starts = [m.end() for m in re.finditer(b'\x00\x00\x01', data)]
    nals = []
    for index, start in enumerate(starts):
        end = starts[index + 1] - 3 if index + 1 < len(starts) else len(data)
        nal = data[start:end]
        while nal.endswith(b'\x00') and index + 1 < len(starts):
            nal = nal[:-1]
        nals.append(nal)
    return nals


def split_lengths(data, size=4):
    nals = []
    at = 0
    while at + size <= len(data):
        length = int.from_bytes(data[at:at + size], 'big')
        nals.append(data[at + size:at + size + length])
        at += size + length
    return nals


def parse_sps(nal):
    reader = BitReader(unescape(nal[1:]))
    sps = {'profile': reader.bits(8)}
    reader.bits(8)
    sps['level'] = reader.bits(8)
    sps['id'] = reader.ue()
    if sps['profile'] in (100, 110, 122, 244, 44, 83, 86, 118, 128, 138, 139, 134, 135):
        chroma = reader.ue()
        if chroma == 3:
            reader.bit()
        reader.ue()
        reader.ue()
        reader.bit()
        if reader.bit():
            raise ValueError('scaling matrices in the SPS')
    sps['log2_frame_num'] = reader.ue() + 4
    sps['poc_type'] = reader.ue()
    if sps['poc_type'] == 0:
        sps['log2_poc_lsb'] = reader.ue() + 4
    elif sps['poc_type'] == 1:
        raise ValueError('POC type 1')
    sps['refs'] = reader.ue()
    reader.bit()
    sps['width'] = (reader.ue() + 1) * 16
    sps['height_mbs'] = reader.ue() + 1
    if not reader.bit():
        raise ValueError('interlaced')
    sps['mbs'] = sps['width'] // 16 * sps['height_mbs']
    return sps


def sps_summary(sps):
    return '%s %d.%d %dx%d ref %d poc %d' % ({66: 'Baseline', 77: 'Main', 100: 'High'}.get(sps['profile'], sps['profile']),
                                             sps['level'] // 10, sps['level'] % 10, sps['width'], sps['height_mbs'] * 16,
                                             sps['refs'], sps['poc_type'])


def parse_pps_ids(nal):
    reader = BitReader(unescape(nal[1:]))
    return reader.ue(), reader.ue()


def parse_slice(nal):
    reader = BitReader(unescape(nal[1:4 + 16]))
    first_mb = reader.ue()
    return first_mb, reader.ue() % 5, reader.ue()


def make_pps(pps_id, sps_id):
    writer = BitWriter()
    writer.ue(pps_id)
    writer.ue(sps_id)
    writer.bits(0, 1)   # CAVLC
    writer.bits(0, 1)   # bottom_field_pic_order_in_frame_present_flag
    writer.ue(0)        # num_slice_groups_minus1
    writer.ue(0)        # num_ref_idx_l0_default_active_minus1
    writer.ue(0)        # num_ref_idx_l1_default_active_minus1
    writer.bits(0, 1)   # weighted_pred_flag
    writer.bits(0, 2)   # weighted_bipred_idc
    writer.se(0)        # pic_init_qp_minus26
    writer.se(0)        # pic_init_qs_minus26
    writer.se(0)        # chroma_qp_index_offset
    writer.bits(1, 1)   # deblocking_filter_control_present_flag
    writer.bits(0, 1)   # constrained_intra_pred_flag
    writer.bits(0, 1)   # redundant_pic_cnt_present_flag
    return bytes([0x68]) + escape(writer.trailing())


def make_sei():
    text = b'ad fixture'
    body = bytes(16) + text
    return bytes([0x06, 5, len(body)]) + escape(body + b'\x80')


def make_slice(sps, pps_id, nal_type, ref_idc, slice_type, first_mb, last_mb, frame_num, poc):
    writer = BitWriter()
    writer.ue(first_mb)
    writer.ue(slice_type + 5)
    writer.ue(pps_id)
    writer.bits(frame_num % (1 << sps['log2_frame_num']), sps['log2_frame_num'])
    if nal_type == 5:
        writer.ue(0)    # idr_pic_id
    if sps['poc_type'] == 0:
        writer.bits(poc % (1 << sps['log2_poc_lsb']), sps['log2_poc_lsb'])
    if slice_type == 1:
        writer.bits(1, 1)   # direct_spatial_mv_pred_flag
    if slice_type in (0, 1):
        writer.bits(0, 1)   # num_ref_idx_active_override_flag
        writer.bits(0, 1)   # ref_pic_list_modification_flag_l0
        if slice_type == 1:
            writer.bits(0, 1)
    if ref_idc:
        if nal_type == 5:
            writer.bits(0, 2)   # no_output_of_prior_pics_flag, long_term_reference_flag
        else:
            writer.bits(0, 1)   # adaptive_ref_pic_marking_mode_flag
    writer.se(0)        # slice_qp_delta
    writer.ue(1)        # disable_deblocking_filter_idc
    width = sps['width'] // 16
    if slice_type == 2:
        # Each macroblock predicts from the one above, or the one to its left, or gray: no residual,
        # so the picture stays flat.
        for mb in range(first_mb, last_mb):
            top = mb - width >= first_mb
            left = mb % width and mb - 1 >= first_mb
            writer.ue(1 if top else 2 if left else 3)
            writer.ue(0)        # intra_chroma_pred_mode, DC
            writer.se(0)        # mb_qp_delta
            writer.bits(1, 1)   # coeff_token: no coefficients in the DC block
    else:
        writer.ue(last_mb - first_mb)   # mb_skip_run
    return bytes([ref_idc << 5 | nal_type]) + escape(writer.trailing())


class Pictures:
    """Makes each captured access unit again with made-up slices."""

    def __init__(self):
        self.sps = {}
        self.frame_num = 0
        self.idr_rank = []

    def access_unit(self, nals, poc):
        out = []
        slices = [nal for nal in nals if nal[0] & 0x1f in (1, 5)]
        ref_idc = slices[0][0] >> 5
        nal_type = slices[0][0] & 0x1f
        if nal_type == 5:
            self.frame_num = 0
        starts = [parse_slice(nal) for nal in slices]
        for nal in nals:
            kind = nal[0] & 0x1f
            if kind == 7:
                sps = parse_sps(nal)
                self.sps[sps['id']] = (sps, nal)
                out.append(nal)
            elif kind == 8:
                pps_id, sps_id = parse_pps_ids(nal)
                self.pps = (pps_id, sps_id)
                out.append(make_pps(pps_id, sps_id))
            elif kind == 9:
                out.append(nal)
            elif kind == 6:
                out.append(make_sei())
            elif kind in (1, 5):
                index = slices.index(nal)
                first_mb, slice_type, pps_id = starts[index]
                sps = self.sps[self.pps[1]][0]
                last_mb = starts[index + 1][0] if index + 1 < len(starts) else sps['mbs']
                out.append(make_slice(sps, pps_id, kind, nal[0] >> 5, slice_type, first_mb, last_mb, self.frame_num, poc))
            else:
                raise ValueError('NAL type %d' % kind)
        if ref_idc:
            self.frame_num += 1
        return out, [starts[0][1], ref_idc, nal_type]


def pocs(times, idrs):
    """POC per picture: twice its rank by PTS since the last IDR."""
    out = [0] * len(times)
    group = []
    for index in range(len(times) + 1):
        if index == len(times) or (idrs[index] and group):
            for rank, member in enumerate(sorted(group, key=lambda at: times[at])):
                out[member] = 2 * rank
            group = []
        if index < len(times):
            group.append(index)
    return out


# Sound.

def tone_frames():
    data = open(TONE, 'rb').read()
    frames = []
    at = 0
    while at < len(data):
        length = ((data[at + 3] & 3) << 11) | (data[at + 4] << 3) | (data[at + 5] >> 5)
        frames.append(data[at:at + length])
        at += length
    return frames


def split_adts(data):
    frames = []
    at = 0
    while at + 7 <= len(data) and data[at] == 0xff:
        length = ((data[at + 3] & 3) << 11) | (data[at + 4] << 3) | (data[at + 5] >> 5)
        frames.append(data[at:at + length])
        at += length
    return frames


# ID3.

def id3_frame(frame_id, body):
    return frame_id.encode() + struct.pack('>I', len(body)) + b'\x00\x00' + body


def id3_text(frame_id, text):
    return id3_frame(frame_id, b'\x03' + text.encode() + b'\x00')


def id3_tag(frames):
    body = b''.join(frames)
    size = len(body)
    synchsafe = bytes([(size >> 21) & 0x7f, (size >> 14) & 0x7f, (size >> 7) & 0x7f, size & 0x7f])
    return b'ID3\x04\x00\x00' + synchsafe + body


def parse_id3(data):
    frames = []
    at = 10
    while at + 10 <= len(data) and data[at] != 0:
        frame_id = data[at:at + 4].decode('latin1')
        size = int.from_bytes(data[at + 4:at + 8], 'big')
        frames.append((frame_id, data[at + 10:at + 10 + size]))
        at += 10 + size
    return frames


def make_id3(captured, remap):
    """The captured tag's frames again, with the values made up. remap.track and remap.date give
    TRCK, TDEN and TDTG in the fixture's numbers and times."""
    frames = []
    for frame_id, body in parse_id3(captured):
        if frame_id == 'TXXX':
            name, _, value = body[1:].partition(b'\x00')
            if name == b'segmentmetadata':
                fields = json.loads(value.rstrip(b'\x00').decode())
                value = json.dumps({key: (0 if isinstance(item, (int, float)) else item) for key, item in fields.items()},
                                   separators=(',', ':'))
                frames.append(id3_frame('TXXX', b'\x03segmentmetadata\x00' + value.encode()))
            elif name == b'content':
                frames.append(id3_frame('TXXX', b'\x03content\x00' + value))
            else:
                raise ValueError('ID3 TXXX %r' % name)
        elif frame_id == 'TRCK':
            frames.append(id3_text('TRCK', str(remap.track(body))))
        elif frame_id in ('TDEN', 'TDTG'):
            frames.append(id3_text(frame_id, remap.date(body)))
        elif frame_id == 'TOFN':
            frames.append(id3_text('TOFN', 'index-%010d.ts' % remap.track(dict(parse_id3(captured))['TRCK'])))
        elif frame_id == 'TSSE':
            frames.append(id3_text('TSSE', 'fixture'))
        else:
            raise ValueError('ID3 frame %s' % frame_id)
    return id3_tag(frames)


# MPEG-TS.

def read_ts(data):
    """The PES of each PID in the order they start, with PAT and PMT where they come."""
    units = []
    open_units = {}
    first_cc = {}
    for at in range(0, len(data), 188):
        packet = data[at:at + 188]
        if packet[0] != 0x47:
            raise ValueError('lost TS sync')
        start = packet[1] & 0x40
        pid = (packet[1] & 0x1f) << 8 | packet[2]
        control = packet[3] >> 4 & 3
        first_cc.setdefault(pid, packet[3] & 15)
        payload_at = 4
        adaptation = None
        if control & 2:
            adaptation = packet[5:5 + packet[4]]
            payload_at += 1 + packet[4]
        payload = packet[payload_at:] if control & 1 else b''
        if pid in (0, 4096):
            units.append({'pid': pid, 'section': payload})
            continue
        if start:
            unit = {'pid': pid, 'data': bytearray(payload), 'pcr': None, 'flags': 0}
            if adaptation:
                unit['flags'] = adaptation[0]
                if adaptation[0] & 0x10:
                    base = int.from_bytes(adaptation[1:5], 'big') << 1 | adaptation[5] >> 7
                    unit['pcr'] = (base, (adaptation[5] & 1) << 8 | adaptation[6])
            units.append(unit)
            open_units[pid] = unit
        elif pid in open_units:
            open_units[pid]['data'] += payload
    for unit in units:
        if 'data' in unit:
            pes = bytes(unit.pop('data'))
            flags = pes[7]
            unit['header'] = pes[:9 + pes[8]]
            unit['pts'] = read_timestamp(pes[9:14]) if flags & 0x80 else None
            unit['dts'] = read_timestamp(pes[14:19]) if flags & 0x40 else None
            unit['payload'] = pes[9 + pes[8]:]
    return units, first_cc


def read_timestamp(data):
    return (data[0] >> 1 & 7) << 30 | data[1] << 22 | (data[2] >> 1) << 15 | data[3] << 7 | data[4] >> 1


def write_timestamp(prefix, value):
    value %= 1 << 33
    return bytes([prefix << 4 | (value >> 29 & 0xe) | 1, value >> 22 & 0xff, (value >> 14 & 0xfe) | 1,
                  value >> 7 & 0xff, (value << 1 & 0xfe) | 1])


def pes_bytes(unit, payload, shift):
    header = bytearray(unit['header'])
    if unit['pts'] is not None:
        header[9:14] = write_timestamp(3 if unit['dts'] is not None else 2, unit['pts'] + shift)
    if unit['dts'] is not None:
        header[14:19] = write_timestamp(1, unit['dts'] + shift)
    length = len(header) - 6 + len(payload)
    if header[4:6] != b'\x00\x00':
        header[4:6] = struct.pack('>H', length)
    return bytes(header) + payload


class TsWriter:
    def __init__(self, counters):
        self.counters = dict(counters)
        self.out = bytearray()

    def packets(self, pid, data, start, adaptation=b''):
        """data as TS packets, adaptation (flags and PCR) in the first one, the last one stuffed."""
        at = 0
        first = True
        while first or at < len(data):
            field = adaptation if first else b''
            room = 184 - (1 + len(field) if field else 0)
            chunk = data[at:at + room]
            at += len(chunk)
            stuffing = room - len(chunk)
            if field:
                header = bytes([len(field) + stuffing]) + field + b'\xff' * stuffing
            elif stuffing == 1:
                header = b'\x00'
            elif stuffing:
                header = bytes([stuffing - 1, 0]) + b'\xff' * (stuffing - 2)
            else:
                header = b''
            counter = self.counters.get(pid, 0)
            self.out += bytes([0x47, (0x40 if first and start else 0) | pid >> 8, pid & 0xff,
                               (3 if header else 1) << 4 | counter]) + header + chunk
            self.counters[pid] = (counter + 1) & 15
            first = False

    def section(self, pid, payload):
        self.packets(pid, payload.rstrip(b'\xff'), True)


# Fragmented MP4.

def boxes(data, at=0, end=None):
    end = len(data) if end is None else end
    while at + 8 <= end:
        size, kind = struct.unpack('>I4s', data[at:at + 8])
        header = 8
        if size == 1:
            size = struct.unpack('>Q', data[at + 8:at + 16])[0]
            header = 16
        yield kind.decode('latin1'), at + header, at + size
        at += size


def box(kind, *parts):
    body = b''.join(parts)
    return struct.pack('>I4s', 8 + len(body), kind.encode()) + body


def full_box(kind, version, flags, *parts):
    return box(kind, struct.pack('>I', version << 24 | flags), *parts)


def find(data, path, at=0, end=None):
    for kind, start, stop in boxes(data, at, end):
        if kind == path[0]:
            if len(path) == 1:
                return start, stop
            found = find(data, path[1:], start, stop)
            if found:
                return found
    return None


def read_init(data):
    tracks = []
    moov = find(data, ['moov'])
    for kind, start, stop in boxes(data, *moov):
        if kind != 'trak':
            continue
        tkhd = find(data, ['tkhd'], start, stop)
        version = data[tkhd[0]]
        track_id = struct.unpack('>I', data[tkhd[0] + (20 if version else 12):][:4])[0]
        mdhd = find(data, ['mdia', 'mdhd'], start, stop)
        timescale = struct.unpack('>I', data[mdhd[0] + (20 if data[mdhd[0]] else 12):][:4])[0]
        hdlr = find(data, ['mdia', 'hdlr'], start, stop)
        handler = data[hdlr[0] + 8:hdlr[0] + 12].decode()
        stsd = find(data, ['mdia', 'minf', 'stbl', 'stsd'], start, stop)
        track = {'id': track_id, 'timescale': timescale, 'handler': handler}
        if handler == 'vide':
            avc1 = stsd[0] + 8
            track['width'], track['height'] = struct.unpack('>HH', data[avc1 + 8 + 24:avc1 + 8 + 28])
            avcc = find(data, ['avcC'], avc1 + 8 + 78, stsd[1])
            config = data[avcc[0]:avcc[1]]
            count = config[5] & 0x1f
            at = 6
            track['sps'] = []
            for _ in range(count):
                length = struct.unpack('>H', config[at:at + 2])[0]
                track['sps'].append(config[at + 2:at + 2 + length])
                at += 2 + length
            count = config[at]
            at += 1
            track['pps'] = []
            for _ in range(count):
                length = struct.unpack('>H', config[at:at + 2])[0]
                track['pps'].append(config[at + 2:at + 2 + length])
                at += 2 + length
            track['avcc_head'] = config[:5]
        tracks.append(track)
    trex = {}
    for kind, start, stop in boxes(data, *find(data, ['moov', 'mvex'])):
        if kind == 'trex':
            values = struct.unpack('>IIIII', data[start + 4:start + 24])
            trex[values[0]] = values[1:]
    for track in tracks:
        track['trex'] = trex[track['id']]
    return tracks


def make_init(tracks, sps_list, pps_list):
    def track_box(track):
        handler = track['handler']
        tkhd = full_box('tkhd', 0, 3, struct.pack('>IIIII', 0, 0, track['id'], 0, 0), bytes(8),
                        struct.pack('>hhhH', 0, 0, 0x100 if handler == 'soun' else 0, 0),
                        struct.pack('>9I', 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000),
                        struct.pack('>II', track.get('width', 0) << 16, track.get('height', 0) << 16))
        mdhd = full_box('mdhd', 0, 0, struct.pack('>IIII', 0, 0, track['timescale'], 0), struct.pack('>HH', 0x55c4, 0))
        hdlr = full_box('hdlr', 0, 0, struct.pack('>I4s', 0, handler.encode()), bytes(12), b'fixture\x00')
        if handler == 'vide':
            config = bytes(track['avcc_head']) + bytes([0xe0 | len(sps_list)])
            for nal in sps_list:
                config += struct.pack('>H', len(nal)) + nal
            config += bytes([len(pps_list)])
            for nal in pps_list:
                config += struct.pack('>H', len(nal)) + nal
            entry = box('avc1', bytes(6), struct.pack('>H', 1), bytes(16), struct.pack('>HH', track['width'], track['height']),
                        struct.pack('>III', 0x480000, 0x480000, 0), struct.pack('>H', 1), bytes(32), struct.pack('>Hh', 0x18, -1),
                        box('avcC', config))
            media_header = full_box('vmhd', 0, 1, bytes(8))
        else:
            config = bytes([0x11, 0x90])
            descriptor = bytes([3, 25, 0, 1, 0, 4, 17, 0x40, 0x15, 0, 0, 0]) + bytes(8) + bytes([5, 2]) + config + bytes([6, 1, 2])
            entry = box('mp4a', bytes(6), struct.pack('>H', 1), bytes(8), struct.pack('>HHHH', 2, 16, 0, 0),
                        struct.pack('>I', track['timescale'] << 16), full_box('esds', 0, 0, descriptor))
            media_header = full_box('smhd', 0, 0, bytes(4))
        stbl = box('stbl', full_box('stsd', 0, 0, struct.pack('>I', 1), entry), full_box('stts', 0, 0, bytes(4)),
                   full_box('stsc', 0, 0, bytes(4)), full_box('stsz', 0, 0, bytes(8)), full_box('stco', 0, 0, bytes(4)))
        dinf = box('dinf', full_box('dref', 0, 0, struct.pack('>I', 1), full_box('url ', 0, 1)))
        return box('trak', tkhd, box('mdia', mdhd, hdlr, box('minf', media_header, dinf, stbl)))

    mvhd = full_box('mvhd', 0, 0, struct.pack('>IIII', 0, 0, 1000, 0), struct.pack('>IH', 0x10000, 0x100), bytes(10),
                    struct.pack('>9I', 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000), bytes(24),
                    struct.pack('>I', max(track['id'] for track in tracks) + 1))
    mvex = box('mvex', *[full_box('trex', 0, 0, struct.pack('>IIIII', track['id'], *track['trex'])) for track in tracks])
    return box('ftyp', b'iso6', struct.pack('>I', 0), b'iso6dash') + box('moov', mvhd, *[track_box(track) for track in tracks], mvex)


def read_fragments(data):
    """Each moof with its trafs and their samples, and the emsg boxes in front of it."""
    fragments = []
    emsgs = []
    moof = None
    for kind, start, stop in boxes(data):
        if kind == 'emsg':
            emsgs.append(data[start:stop])
        elif kind == 'moof':
            moof = {'start': start - 8, 'emsg': emsgs, 'trafs': []}
            emsgs = []
            for inner, inner_start, inner_stop in boxes(data, start, stop):
                if inner == 'mfhd':
                    moof['sequence'] = struct.unpack('>I', data[inner_start + 4:inner_start + 8])[0]
                elif inner == 'traf':
                    moof['trafs'].append(read_traf(data, inner_start, inner_stop))
            fragments.append(moof)
        elif kind == 'mdat':
            for traf in moof['trafs']:
                at = moof['start'] + traf['data_offset']
                for sample in traf['samples']:
                    sample['data'] = data[at:at + sample['size']]
                    at += sample['size']
    return fragments


def read_traf(data, start, stop):
    traf = {}
    for kind, at, end in boxes(data, start, stop):
        body = data[at:end]
        if kind == 'tfhd':
            flags = int.from_bytes(body[1:4], 'big')
            traf['tfhd_flags'] = flags
            traf['track'] = struct.unpack('>I', body[4:8])[0]
            rest = body[8:]
            traf['tfhd_rest'] = rest
            fields = {}
            at_field = 0
            for flag, name, size in ((1, 'base', 8), (2, 'description', 4), (8, 'duration', 4), (0x10, 'size', 4), (0x20, 'flags', 4)):
                if flags & flag:
                    fields[name] = int.from_bytes(rest[at_field:at_field + size], 'big')
                    at_field += size
            traf['defaults'] = fields
        elif kind == 'tfdt':
            traf['tfdt_version'] = body[0]
            traf['tfdt'] = int.from_bytes(body[4:12] if body[0] else body[4:8], 'big')
        elif kind == 'trun':
            version = body[0]
            flags = int.from_bytes(body[1:4], 'big')
            count = struct.unpack('>I', body[4:8])[0]
            at_field = 8
            traf['trun_version'] = version
            traf['trun_flags'] = flags
            if flags & 1:
                traf['data_offset'] = struct.unpack('>i', body[at_field:at_field + 4])[0]
                at_field += 4
            if flags & 4:
                traf['first_flags'] = struct.unpack('>I', body[at_field:at_field + 4])[0]
                at_field += 4
            samples = []
            for _ in range(count):
                sample = {}
                for flag, name in ((0x100, 'duration'), (0x200, 'size'), (0x400, 'flags'), (0x800, 'cto')):
                    if flags & flag:
                        sample[name] = struct.unpack('>i' if name == 'cto' and version else '>I', body[at_field:at_field + 4])[0]
                        at_field += 4
                if 'size' not in sample:
                    sample['size'] = traf['defaults'].get('size', 0)
                samples.append(sample)
            traf['samples'] = samples
    return traf


def write_fragment(moof, shift_ticks):
    """moof and mdat again, with the samples' new data and tfdt moved by shift_ticks[track]."""
    def traf_box(traf, data_offset):
        tfhd = full_box('tfhd', 0, traf['tfhd_flags'], struct.pack('>I', traf['track']), traf['tfhd_rest'])
        time = traf['tfdt'] + shift_ticks[traf['track']]
        tfdt = full_box('tfdt', traf['tfdt_version'], 0, struct.pack('>Q' if traf['tfdt_version'] else '>I', time))
        flags = traf['trun_flags']
        fields = struct.pack('>I', len(traf['samples']))
        if flags & 1:
            fields += struct.pack('>i', data_offset)
        if flags & 4:
            fields += struct.pack('>I', traf['first_flags'])
        for sample in traf['samples']:
            for flag, name in ((0x100, 'duration'), (0x200, 'size'), (0x400, 'flags'), (0x800, 'cto')):
                if flags & flag:
                    value = len(sample['new']) if name == 'size' else sample[name]
                    fields += struct.pack('>i' if name == 'cto' and traf['trun_version'] else '>I', value)
        return box('traf', tfhd, tfdt, full_box('trun', traf['trun_version'], flags, fields))

    offsets = [0] * len(moof['trafs'])
    for _ in range(2):
        head = box('moof', full_box('mfhd', 0, 0, struct.pack('>I', moof['sequence'])),
                   *[traf_box(traf, offsets[index]) for index, traf in enumerate(moof['trafs'])])
        at = len(head) + 8
        for index, traf in enumerate(moof['trafs']):
            offsets[index] = at
            at += sum(len(sample['new']) for sample in traf['samples'])
    payload = b''.join(sample['new'] for traf in moof['trafs'] for sample in traf['samples'])
    return head + box('mdat', payload)


def make_emsg(captured, remap):
    version = captured[0]
    if version:
        raise ValueError('emsg version 1')
    at = 4
    scheme_end = captured.index(b'\x00', at)
    value_end = captured.index(b'\x00', scheme_end + 1)
    fixed = captured[value_end + 1:value_end + 17]
    message = captured[value_end + 17:]
    return full_box('emsg', 0, 0, captured[at:value_end + 1], fixed, make_id3(message, remap))


# Playlists.

def parse_date(text):
    whole, _, fraction = text.rstrip('Z').partition('.')
    stamp = datetime.datetime.strptime(whole, '%Y-%m-%dT%H:%M:%S').replace(tzinfo=datetime.timezone.utc).timestamp()
    return stamp + (int(fraction) / 10 ** len(fraction) if fraction else 0)


def format_date(stamp):
    millis = int(round(stamp * 1000))
    whole = datetime.datetime.fromtimestamp(millis // 1000, datetime.timezone.utc)
    return whole.strftime('%Y-%m-%dT%H:%M:%S') + '.%03dZ' % (millis % 1000)


def attribute_list(text):
    out = []
    for match in re.finditer(r'([A-Z0-9-]+)=("[^"]*"|[^,]*)', text):
        out.append([match.group(1), match.group(2)])
    return out


def read_playlist(text):
    """Header lines, and each segment with the lines in front of it. A segment's number is its place
    after MEDIA-SEQUENCE: the captures name segments by URL, and the ads of a pod share theirs."""
    header = []
    segments = []
    pending = []
    first = 0
    for line in text.splitlines():
        if not line:
            continue
        if line.startswith('#EXT-X-MEDIA-SEQUENCE:'):
            first = int(line.split(':')[1])
        if line.startswith('seg-'):
            segments.append({'sequence': first + len(segments), 'lines': pending})
            pending = []
        elif not segments and not pending and not line.startswith(('#EXT-X-DATERANGE', '#EXT-X-MAP', '#EXT-X-DISCONTINUITY', '#EXTINF',
                                                                    '#EXT-X-PROGRAM-DATE-TIME')):
            header.append(line)
        else:
            pending.append(line)
    for segment in segments:
        segment['pdt'] = next((parse_date(line.split(':', 1)[1]) for line in segment['lines'] if line.startswith('#EXT-X-PROGRAM-DATE-TIME')), None)
        segment['duration'] = next((float(line[8:].split(',')[0]) for line in segment['lines'] if line.startswith('#EXTINF')), 0)
        segment['live'] = any(line.startswith('#EXTINF') and line.endswith(',live') for line in segment['lines'])
    return header, segments, pending


class Fixture:
    def __init__(self, spec, captures):
        self.spec = spec
        self.name = spec['name']
        self.folder = os.path.join(captures, spec['capture'])
        self.segments = os.path.join(self.folder, 'segments', spec['rung'])
        folder = os.path.join(self.folder, 'playlists', spec['rung'])
        names = sorted(os.listdir(folder))
        if 'polls' in spec:
            names = names[spec['polls'][0] - 1:spec['polls'][1]]
        self.polls = [read_playlist(open(os.path.join(folder, name)).read()) for name in names]
        self.fmp4 = os.path.exists(os.path.join(self.segments, 'init-0.mp4'))
        self.keep = sorted(spec['keep'])
        self.broadcast = sorted(spec.get('broadcast', []))
        self.info = {}
        for header, segments, _ in self.polls:
            for segment in segments:
                self.info.setdefault(segment['sequence'], segment)
        self.timeline()

    def media_start(self, sequence):
        path = os.path.join(self.segments, '%d.mp4' % sequence)
        data = open(path, 'rb').read()
        fragment = read_fragments(data)[0]
        return min(traf['tfdt'] for traf in fragment['trafs'] if traf['track'] == self.video_track)

    def timeline(self):
        """Which dropped segments each kept one follows, in playlist time."""
        session = sorted(sequence for sequence in self.info if sequence < 10000 or not self.broadcast)
        if self.broadcast:
            session = [sequence for sequence in session if sequence < self.broadcast[0] - 100]
        self.dropped = [(self.info[sequence]['pdt'], self.info[sequence]['duration'], self.info[sequence]['live'])
                        for sequence in session if sequence not in self.keep]
        self.number = {sequence: index for index, sequence in enumerate(self.keep)}
        if self.fmp4:
            init = read_init(open(os.path.join(self.segments, 'init-0.mp4'), 'rb').read())
            self.video_track = next(track['id'] for track in init if track['handler'] == 'vide')
        first = self.info[self.keep[0]]['pdt']
        self.base = self.cut(first) - first % 1
        self.twin = {}
        if self.broadcast:
            starts = {self.media_start(sequence): sequence for sequence in session if os.path.exists(os.path.join(self.segments, '%d.mp4' % sequence))}
            for sequence in self.broadcast:
                start = self.media_start(sequence)
                if start in starts:
                    self.twin[sequence] = starts[start]
            first = self.broadcast[0]
            offset = first - self.twin[first]
            for index, sequence in enumerate(self.broadcast):
                self.number[sequence] = self.number[self.twin[first]] + offset + index

    def cut(self, stamp, ad_start=None):
        """stamp with the dropped time before it taken out. In an ad, only the ad's own drops count."""
        removed = 0
        for start, duration, live in self.dropped:
            if ad_start is not None and (start < ad_start - 0.01 or live):
                continue
            if start + duration <= stamp + 0.0005:
                removed += duration
            elif start < stamp:
                removed += stamp - start
        return stamp - removed

    def map_time(self, stamp):
        return self.cut(stamp) - self.base

    def ad_start(self, sequence):
        segment = self.info[sequence]
        if segment['live']:
            return None
        # The first segment of the ad it's in: the nearest ad segment behind it after a discontinuity.
        at = sequence
        while at - 1 in self.info and not self.info[at - 1]['live'] and \
                not any(line == '#EXT-X-DISCONTINUITY' for line in self.info[at]['lines']):
            at -= 1
        return self.info[at]['pdt']

    def shift(self, sequence):
        """Seconds each kept segment's media times move by."""
        if sequence in self.twin:
            sequence = self.twin[sequence]
        elif sequence in self.broadcast:
            sequence = self.twin[max(key for key in self.twin if key < sequence)]
        segment = self.info[sequence]
        ad_start = self.ad_start(sequence)
        if ad_start is not None:
            return self.cut(segment['pdt'], ad_start) - segment['pdt']
        return self.cut(segment['pdt']) - segment['pdt']

    def new_pdt(self, sequence):
        segment = self.info[sequence]
        if sequence in self.broadcast:
            twin = self.twin.get(sequence)
            if twin is None:
                previous = sequence - 1
                return self.new_pdt(previous) + self.info[previous]['duration']
            return self.map_time(self.info[twin]['pdt']) + segment['pdt'] - self.info[twin]['pdt']
        return self.map_time(segment['pdt'])


def rewrite_daterange(line, fixture):
    attributes = attribute_list(line[len('#EXT-X-DATERANGE:'):])
    values = dict(attributes)
    kind = values.get('CLASS', '').strip('"')
    start = parse_date(values['START-DATE'].strip('"')) if 'START-DATE' in values else None
    duration = float(values['DURATION']) if 'DURATION' in values else None
    new_start = fixture.map_time(start) if start is not None else None
    if kind in ('twitch-stitched-ad', 'twitch-ad-quartile') and start is not None:
        # A quartile or ad that starts in dropped time goes with it.
        if any(begin - 0.0005 <= start < begin + length - 0.0005 for begin, length, _ in fixture.dropped):
            return None
    # Twitch shuffles the attributes on every load; they go out in one order.
    standard = ['ID', 'CLASS', 'START-DATE', 'END-DATE', 'DURATION', 'PLANNED-DURATION', 'END-ON-NEXT']
    attributes.sort(key=lambda item: (standard.index(item[0]) if item[0] in standard else len(standard), item[0]))
    out = []
    for name, value in attributes:
        quoted = value.startswith('"')
        text = value.strip('"')
        if name == 'ID':
            number = int(new_start + EPOCH) if new_start is not None else 0
            if kind == 'twitch-stitched-ad':
                new_duration = fixture.cut(start + duration, start) - start
                text = 'stitched-ad-%d-%d' % (number, round(new_duration * 1000) * 1000000)
            elif kind == 'twitch-ad-quartile':
                text = 'quartile-%d-%s' % (number, values.get('X-TV-TWITCH-AD-QUARTILE', '"0"').strip('"'))
            elif kind == 'twitch-stream-source':
                text = 'source-%d' % number
            elif kind == 'timestamp':
                text = 'playlist-creation-%d' % number
            elif kind == 'twitch-session':
                text = 'playlist-session-%d' % number
            elif kind == 'twitch-trigger':
                text = 'trigger-%d' % number
            else:
                text = 'assignment'
        elif name == 'CLASS':
            pass
        elif name == 'START-DATE':
            text = format_date(new_start + EPOCH)
        elif name == 'DURATION':
            if kind == 'twitch-stitched-ad':
                text = '%.3f' % (fixture.cut(start + duration, start) - start)
        elif name == 'X-SERVER-TIME':
            text = '%.2f' % (new_start + EPOCH)
        elif name in ('END-ON-NEXT', 'X-TV-TWITCH-AD-POD-LENGTH', 'X-TV-TWITCH-AD-POD-POSITION', 'X-TV-TWITCH-AD-AD-FORMAT',
                      'X-TV-TWITCH-AD-DSA-VERSION', 'X-TV-TWITCH-AD-DSA-SS-CONTEXT', 'X-TV-TWITCH-AD-DSA-SS-LOCATION',
                      'X-TV-TWITCH-AD-LOUDNESS', 'X-TV-TWITCH-AD-ROLL-TYPE', 'X-TV-TWITCH-AD-QUARTILE'):
            pass
        elif name in ('X-TV-TWITCH-AD-CREATIVE-ID', 'X-TV-TWITCH-AD-AF-ICR-CREATIVE-ID'):
            text = CREATIVE
        elif name in ('X-TV-TWITCH-AD-LINE-ITEM-ID', 'X-TV-TWITCH-AD-AF-ICR-AD-ID'):
            text = LINE_ITEM
        elif name in ('X-TV-TWITCH-AD-AF-ICR-MEDIA-DURATION', 'X-TV-TWITCH-AD-POD-FILLED-DURATION'):
            ad = fixture.cut(start + duration, start) - start
            count = int(text) // 30 if text.isdigit() and int(text) >= 30 else 1
            text = str(int(round(ad)) * count)
        elif name == 'X-TV-TWITCH-STREAM-SOURCE':
            text = 'live' if text == 'live' else 'Amazon|' + CREATIVE
        elif name in ('X-TV-TWITCH-NODE', 'X-TV-TWITCH-CLUSTER'):
            text = 'fixture'
        else:
            text = '[redacted]'
        out.append('%s=%s' % (name, '"%s"' % text if quoted else text))
    return '#EXT-X-DATERANGE:' + ','.join(out)


# Segments.

def text_of(body):
    return body[1:].rstrip(b'\x00').decode()


class Remap:
    """ID3 values in a segment. Live ones count and date from the broadcast, so they keep their
    offset from the fixture's numbers and go through its time cut; an ad's count from 0 within the
    ad and are dated when it was made."""

    def __init__(self, fixture, sequence):
        self.fixture = fixture
        self.sequence = sequence
        self.live = fixture.info[fixture.twin.get(sequence, sequence)]['live']

    def track(self, body):
        value = int(text_of(body))
        return value - self.sequence + self.fixture.number[self.sequence] if self.live else value

    def date(self, body):
        if not self.live:
            return format_date(EPOCH)[:19]
        return format_date(self.fixture.map_time(parse_date(text_of(body))) + EPOCH)[:19]


class Media:
    def __init__(self):
        # tone.aac's frames of 90 bytes or less, which keeps the fMP4 fixtures small.
        self.tone = [frame for frame in tone_frames()[1:] if len(frame) <= 90]
        self.written = {}

    def ts_segment(self, fixture, sequence, counters):
        data = open(os.path.join(fixture.segments, '%d.ts' % sequence), 'rb').read()
        units, first_cc = read_ts(data)
        shift = round(fixture.shift(sequence) * 90000)
        pictures = Pictures()
        video = [unit for unit in units if unit.get('pid') == 257]
        times = [unit['pts'] for unit in video]
        au_nals = [split_annexb(unit['payload']) for unit in video]
        idrs = [any(nal[0] & 0x1f == 5 for nal in nals) for nals in au_nals]
        poc = pocs(times, idrs)
        writer = TsWriter(counters if counters else first_cc)
        video_index = 0
        audio_index = 0
        remap = Remap(fixture, sequence)
        shape = None
        for unit in units:
            if 'section' in unit:
                writer.section(unit['pid'], unit['section'])
                continue
            pid = unit['pid']
            if pid == 257:
                nals, kind = pictures.access_unit(au_nals[video_index], poc[video_index])
                if shape is None:
                    shape = sps_summary(next(iter(pictures.sps.values()))[0])
                video_index += 1
                payload = b''.join(b'\x00\x00\x00\x01' + nal for nal in nals)
            elif pid == 256:
                frames = split_adts(unit['payload'])
                payload = b''
                for _ in frames:
                    payload += self.tone[audio_index % len(self.tone)]
                    audio_index += 1
            elif pid == 258:
                payload = make_id3(unit['payload'], remap)
            else:
                raise ValueError('PID %d' % pid)
            adaptation = b''
            if unit['pcr'] is not None:
                base = (unit['pcr'][0] + shift) % (1 << 33)
                extension = unit['pcr'][1]
                adaptation = bytes([unit['flags']]) + struct.pack('>I', base >> 1) + bytes([(base & 1) << 7 | 0x7e | extension >> 8, extension & 0xff])
            elif unit['flags']:
                adaptation = bytes([unit['flags']])
            writer.packets(pid, pes_bytes(unit, payload, shift), True, adaptation)
        return bytes(writer.out), writer.counters, shape

    def mp4_segment(self, fixture, sequence, tracks):
        data = open(os.path.join(fixture.segments, '%d.mp4' % sequence), 'rb').read()
        fragments = read_fragments(data)
        seconds = fixture.shift(sequence)
        shift_ticks = {track['id']: round(seconds * track['timescale']) for track in tracks}
        video = next(track for track in tracks if track['handler'] == 'vide')
        pictures = Pictures()
        for nal in video['sps']:
            sps = parse_sps(nal)
            pictures.sps[sps['id']] = (sps, nal)
        pictures.pps = parse_pps_ids(video['pps'][0])
        samples = []
        for fragment in fragments:
            for traf in fragment['trafs']:
                if traf['track'] != video['id']:
                    continue
                time = traf['tfdt']
                for sample in traf['samples']:
                    duration = sample.get('duration', traf['defaults'].get('duration', video['trex'][1]))
                    samples.append((sample, time + sample.get('cto', 0)))
                    time += duration
        nal_lists = [split_lengths(sample['data']) for sample, _ in samples]
        idrs = [any(nal[0] & 0x1f == 5 for nal in nals) for nals in nal_lists]
        poc = pocs([time for _, time in samples], idrs)
        for index, (sample, _) in enumerate(samples):
            nals, _ = pictures.access_unit(nal_lists[index], poc[index])
            sample['new'] = b''.join(struct.pack('>I', len(nal)) + nal for nal in nals)
        audio_index = 0
        remap = Remap(fixture, sequence)
        out = b''
        for fragment in fragments:
            for traf in fragment['trafs']:
                if traf['track'] == video['id']:
                    continue
                for sample in traf['samples']:
                    frame = self.tone[audio_index % len(self.tone)]
                    audio_index += 1
                    sample['new'] = frame[7:]
            out += b''.join(make_emsg(emsg, remap) for emsg in fragment['emsg'])
            out += write_fragment(fragment, shift_ticks)
        return out, sps_summary(pictures.sps[pictures.pps[1]][0])

    def save(self, folder, name, data):
        digest = hashlib.sha256(data).hexdigest()
        if digest in self.written:
            return self.written[digest]
        self.written[digest] = name
        with open(os.path.join(folder, name), 'wb') as file:
            file.write(data)
        return name


def build(fixture, media, output):
    names = {}
    shapes = {}
    extension = 'mp4' if fixture.fmp4 else 'ts'
    inits = {}
    if fixture.fmp4:
        for index in range(4):
            path = os.path.join(fixture.segments, 'init-%d.mp4' % index)
            if not os.path.exists(path):
                break
            tracks = read_init(open(path, 'rb').read())
            video = next(track for track in tracks if track['handler'] == 'vide')
            pps = [make_pps(*parse_pps_ids(nal)) for nal in video['pps']]
            inits[index] = tracks
            names[('init', index)] = media.save(output, '%s-init-%d.mp4' % (fixture.name, index), make_init(tracks, video['sps'], pps))
    counters = {}
    ordered = [sequence for sequence in fixture.keep] + fixture.broadcast
    for sequence in ordered:
        if sequence in fixture.twin and fixture.twin[sequence] in names:
            names[sequence] = names[fixture.twin[sequence]]
            shapes[sequence] = shapes[fixture.twin[sequence]]
            continue
        if fixture.fmp4:
            source = fixture.twin.get(sequence, sequence)
            init = 1 if fixture.info[source]['live'] else 0
            data, shape = media.mp4_segment(fixture, sequence, inits[init])
        else:
            # The continuity counters carry on through the kept segments of one timeline.
            if any(line == '#EXT-X-DISCONTINUITY' for line in fixture.info[sequence]['lines']):
                counters = {}
            data, counters, shape = media.ts_segment(fixture, sequence, counters)
        shapes[sequence] = shape
        names[sequence] = media.save(output, '%s-%d.%s' % (fixture.name, fixture.number[sequence], extension), data)

    playlists = []
    keys = []
    for header, segments, trailing in fixture.polls:
        listed = [segment for segment in segments if segment['sequence'] in names]
        if not listed:
            continue
        lines = []
        for line in header:
            if line.startswith('#EXT-X-MEDIA-SEQUENCE'):
                lines.append('#EXT-X-MEDIA-SEQUENCE:%d' % fixture.number[listed[0]['sequence']])
            elif line.startswith('#EXT-X-TWITCH-LIVE-SEQUENCE'):
                offset = int(line.split(':')[1]) - segments[0]['sequence']
                lines.append('#EXT-X-TWITCH-LIVE-SEQUENCE:%d' % (fixture.number[listed[0]['sequence']] + offset))
            elif line.startswith('#EXT-X-TWITCH-ELAPSED-SECS'):
                lines.append('#EXT-X-TWITCH-ELAPSED-SECS:%.3f' % (100 + fixture.new_pdt(listed[0]['sequence'])))
            elif line.startswith('#EXT-X-TWITCH-TOTAL-SECS'):
                last = listed[-1]['sequence']
                lines.append('#EXT-X-TWITCH-TOTAL-SECS:%.3f' % (100 + fixture.new_pdt(last) + fixture.info[last]['duration']))
            else:
                lines.append(line)
        pending = []
        for segment in segments:
            sequence = segment['sequence']
            kept = sequence in names
            for line in segment['lines']:
                if line.startswith('#EXT-X-DATERANGE'):
                    pending.append(rewrite_daterange(line, fixture))
                elif line.startswith('#EXT-X-TWITCH-LIVE-SEQUENCE') and kept:
                    offset = int(line.split(':')[1]) - sequence
                    pending.append('#EXT-X-TWITCH-LIVE-SEQUENCE:%d' % (fixture.number[sequence] + offset))
                elif line == '#EXT-X-DISCONTINUITY':
                    pending.append(line)
                elif line.startswith('#EXT-X-MAP'):
                    source = fixture.twin.get(sequence, sequence)
                    pending.append('#EXT-X-MAP:URI="%s"' % names[('init', 1 if fixture.info[source]['live'] else 0)])
            if not kept:
                # A dropped segment's tags move on to the next kept one.
                continue
            for index, line in enumerate(pending):
                if line and line not in pending[:index]:
                    lines.append(line)
            pending = []
            lines.append('#EXT-X-PROGRAM-DATE-TIME:%s' % format_date(fixture.new_pdt(sequence) + EPOCH))
            lines.append('#EXTINF:%.3f,%s' % (segment['duration'], 'live' if segment['live'] else 'Amazon|' + CREATIVE))
            lines.append(names[sequence])
        prefetch = 0
        for line in trailing:
            if line.startswith('#EXT-X-TWITCH-PREFETCH'):
                prefetch += 1
                lines.append('#EXT-X-TWITCH-PREFETCH:prefetch-%d.%s' % (prefetch, extension))
            elif line.startswith('#EXT-X-DATERANGE'):
                rewritten = rewrite_daterange(line, fixture)
                if rewritten:
                    lines.append(rewritten)
            elif line == '#EXT-X-DISCONTINUITY':
                lines.append(line)
            elif line.startswith('#EXT-X-MAP'):
                # The init of the segment still to come, the other one from the last listed.
                source = fixture.twin.get(segments[-1]['sequence'], segments[-1]['sequence'])
                lines.append('#EXT-X-MAP:URI="%s"' % names[('init', 0 if fixture.info[source]['live'] else 1)])
            elif line.startswith('#EXT-X-TWITCH-LIVE-SEQUENCE'):
                # It names the segment still to come.
                offset = int(line.split(':')[1]) - segments[-1]['sequence'] - 1
                lines.append('#EXT-X-TWITCH-LIVE-SEQUENCE:%d' % (fixture.number[listed[-1]['sequence']] + 1 + offset))
            else:
                raise ValueError('after the last segment: ' + line[:40])
        text = '\n'.join(lines) + '\n'
        # A poll that only moved the server's clock isn't kept.
        key = [line for line in lines if not line.startswith('#EXT-X-TWITCH-TOTAL-SECS') and 'CLASS="timestamp"' not in line
               and 'CLASS="twitch-session"' not in line]
        if not playlists or keys[-1] != key:
            playlists.append(text)
            keys.append(key)
    for index, text in enumerate(playlists):
        with open(os.path.join(output, '%s-%02d.m3u8' % (fixture.name, index)), 'w') as file:
            file.write(text)
    return playlists, shapes


def main():
    if len(sys.argv) != 3:
        sys.exit('make-ad-fixtures.py <captures folder> <output folder>')
    captures, output = sys.argv[1:]
    os.makedirs(output, exist_ok=True)
    for name in os.listdir(output):
        if name.endswith(('.ts', '.mp4', '.m3u8')):
            os.remove(os.path.join(output, name))
    media = Media()
    for spec in FIXTURES:
        fixture = Fixture(spec, captures)
        playlists, shapes = build(fixture, media, output)
        print('%s: %d playlists, %d segments' % (fixture.name, len(playlists), len(shapes)))
        for sequence, shape in shapes.items():
            print('  %d -> %d  %s' % (sequence, fixture.number[sequence], shape))
    total = sum(os.path.getsize(os.path.join(output, name)) for name in os.listdir(output))
    print('%d files, %d bytes' % (len(os.listdir(output)), total))


if __name__ == '__main__':
    main()
