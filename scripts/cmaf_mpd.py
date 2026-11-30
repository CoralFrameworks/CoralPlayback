import struct
import sys

path = sys.argv[1]
data = open(path, "rb").read()
boxes = []
offset = 0
while offset + 8 <= len(data):
    size, box_type = struct.unpack(">I4s", data[offset:offset + 8])
    if size == 1:
        size = struct.unpack(">Q", data[offset + 8:offset + 16])[0]
    if size < 8:
        break
    boxes.append((box_type.decode("latin1"), offset, size))
    offset += size

first_moof = next((index for index, box in enumerate(boxes) if box[0] == "moof"), -1)
if first_moof <= 0:
    raise SystemExit("no fragmented moof")
init_end = boxes[first_moof][1] - 1
segments = []
for index in range(first_moof, len(boxes) - 1):
    if boxes[index][0] != "moof":
        continue
    mdat = boxes[index + 1]
    if mdat[0] != "mdat":
        continue
    start = boxes[index][1]
    end = mdat[1] + mdat[2] - 1
    segments.append((start, end))

media = path.replace("\\", "/").rsplit("/", 1)[-1]
with open(path.rsplit(".", 1)[0] + ".mpd", "w", encoding="utf-8") as handle:
    handle.write('<?xml version="1.0" encoding="utf-8"?>\n')
    handle.write('<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" type="static" '
                 'mediaPresentationDuration="PT%dS" profiles="urn:mpeg:dash:profile:isoff-live:2011">\n'
                 % (2 * len(segments)))
    handle.write('<Period duration="PT%dS"><AdaptationSet mimeType="video/mp4">'
                 '<Representation id="v" bandwidth="1000000" width="1280" height="720">\n'
                 % (2 * len(segments)))
    handle.write('<SegmentList timescale="1000" duration="2000">\n')
    handle.write('<Initialization sourceURL="%s" range="0-%d"/>\n' % (media, init_end))
    for start, end in segments:
        handle.write('<SegmentURL media="%s" mediaRange="%d-%d"/>\n' % (media, start, end))
    handle.write('</SegmentList></Representation></AdaptationSet></Period></MPD>\n')
