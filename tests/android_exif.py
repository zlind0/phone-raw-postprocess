"""Compare Android JPEG/AVIF EXIF to a source DNG (requires Pillow and tifffile)."""
import argparse
from pathlib import Path
from PIL import Image
from tifffile import TiffFile


def check(source, output):
    data = output.read_bytes()
    if output.suffix.lower() == ".avif":
        assert data[4:8] == b"ftyp" and b"avif" in data[:32]
        # libavif writes the primary image spatial extents in an ispe box.
        pos = data.index(b"ispe") + 8
        size = tuple(int.from_bytes(data[i:i + 4], "big") for i in (pos, pos + 4))
        assert b"Exif" in data
        offsets = [data.find(marker) for marker in (b"II*\0", b"MM\0*")]
        start = min(i for i in offsets if i >= 0)
        exif = Image.Exif()
        exif.load(data[start:])
    else:
        with Image.open(output) as image:
            size = image.size
            exif = image.getexif()
    details = exif.get_ifd(34665)
    assert exif[274] == 1
    assert size == (exif[256], exif[257]) == (details[40962], details[40963])
    with TiffFile(source) as dng:
        tags = dng.pages[0].tags
        for key in (271, 272, 306):
            if key in tags:
                assert tags[key].value == exif[key], key
        for key in (33434, 33437, 34855, 37386):
            if key in tags:
                value = tags[key].value
                if isinstance(value, tuple):
                    value = value[0] / value[1]
                assert float(details[key]) == value, key
        if 34665 in tags:
            block = tags[34665].value
            for key, name in [(36867, "DateTimeOriginal"), (42036, "LensModel")]:
                if name in block:
                    assert details[key] == block[name], name
        if 34853 in tags and "GPSLatitude" in tags[34853].value:
            gps = exif.get_ifd(34853)
            for key, name in [(2, "GPSLatitude"), (4, "GPSLongitude")]:
                coords = tags[34853].value[name]
                assert tuple(map(float, gps[key])) == tuple(coords[i]/coords[i+1] for i in (0, 2, 4))
    print(output.name, size, "EXIF OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("outputs", type=Path, nargs="+")
    args = parser.parse_args()
    for output in args.outputs:
        check(args.source, output)
