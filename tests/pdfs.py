"""PDFs made here for the tests and the preview: nothing in them is anybody's."""
import zlib


def raw(objects, trailer="", junk=0):
    """objects: what stands in 1 0 obj, 2 0 obj ...; the first is the catalogue. junk: that many bytes that nothing points to, before the last object"""
    out, at = bytearray(b"%PDF-1.5\n%\xe2\xe3\xcf\xd3\n"), []
    for n, o in enumerate(objects, 1):
        if junk and n == len(objects): out += b"%" + b"x" * junk + b"\n"
        at.append(len(out)); out += b"%d 0 obj\n" % n + (o if isinstance(o, bytes) else o.encode("latin-1")) + b"\nendobj\n"
    x = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(at) + 1) + b"".join(b"%010d 00000 n \n" % a for a in at)
    return bytes(out + b"trailer\n<</Size %d/Root 1 0 R%s>>\nstartxref\n%d\n%%%%EOF\n" % (len(at) + 1, trailer.encode("latin-1"), x))


def stream(data, more="", pack=True):
    if isinstance(data, str): data = data.encode("cp1252")
    if pack: data = zlib.compress(data); more += "/Filter/FlateDecode"
    return b"<<" + more.encode() + b"/Length %d>>stream\n" % len(data) + data + b"\nendstream"


FONTS = "/Font<</R 3 0 R/B 4 0 R/T 5 0 R>>"


def make(pages, images=(), junk=0, trailer="", size=(595, 842)):
    """pages: what each draws. images: (width, height, JPEG), as /I0, /I1 ..."""
    enc = "/Encoding/WinAnsiEncoding>>"
    objects = [None, None, "<</Type/Font/Subtype/Type1/BaseFont/Helvetica" + enc, "<</Type/Font/Subtype/Type1/BaseFont/Helvetica-Bold" + enc, "<</Type/Font/Subtype/Type1/BaseFont/Times-Roman" + enc]
    x = ""
    for k, (w, h, data) in enumerate(images):
        objects.append(stream(data, "/Type/XObject/Subtype/Image/Width %d/Height %d/ColorSpace/DeviceRGB/BitsPerComponent 8/Filter/DCTDecode" % (w, h), False)); x += "/I%d %d 0 R" % (k, len(objects))
    kids = []
    for p in pages:
        objects.append(stream(p)); objects.append("<</Type/Page/Parent 2 0 R/MediaBox[0 0 %d %d]/Contents %d 0 R/Resources<<%s/XObject<<%s>>>>>>" % (*size, len(objects), FONTS, x)); kids.append("%d 0 R" % len(objects))
    objects[0], objects[1] = "<</Type/Catalog/Pages 2 0 R>>", "<</Type/Pages/Kids[%s]/Count %d>>" % (" ".join(kids), len(kids))
    return raw(objects, trailer, junk)


def text(x, y, size, s, font="R", ink="0.13 0.16 0.22"): return "BT %s rg /%s %g Tf %g %g Td (%s) Tj ET\n" % (ink, font, size, x, y, s.replace("\\", "\\\\").replace("(", "\\(").replace(")", "\\)"))
def box(x, y, w, h, ink): return "%s rg %g %g %g %g re f\n" % (ink, x, y, w, h)


def lines(x, y, step, size, rows, font="T"): return "".join(text(x, y - i * step, size, r, font) for i, r in enumerate(rows))


STORY = ("The engine oil and its filter are changed at every service, or once a year at the latest.", "Use only oil of the grade that is written on the plate under the bonnet. The level is",
         "read on the display with the engine warm and the car on level ground. Between two", "services up to one litre may be needed; more than that is a reason to visit the workshop.", "Brake fluid takes up water with time. It is changed every second year whatever the",
         "distance, and the discs and pads are looked at on every visit.")


def book(n, photo=None):
    """a service book of n pages; photo: (w, h, JPEG) for the first one"""
    blue, pale = "0.10 0.30 0.55", "0.92 0.95 0.98"
    pages = [box(0, 0, 595, 842, pale) + box(0, 560, 595, 282, blue) + text(50, 700, 40, "Service book", "B", "1 1 1") + text(50, 662, 17, "What is done, and when", "R", "0.8 0.9 1") +
             ("q 495 0 0 330 50 190 cm /I0 Do Q\n" if photo else "") + text(50, 120, 13, "Keep this book in the car.") + text(50, 98, 11, "Made up for a picture of an app.", "R", "0.45 0.5 0.6")]
    for k in range(2, n + 1):
        p = text(50, 770, 24, "%d. %s" % (k - 1, ("Oil and brakes", "Tyres", "Lights", "Battery", "Air and filters")[(k - 2) % 5]), "B", blue) + box(50, 755, 495, 2, blue) + lines(50, 722, 19, 12.2, STORY)
        p += box(50, 560, 495, 26, blue) + text(60, 568, 12, "Distance", "B", "1 1 1") + text(220, 568, 12, "What is done", "B", "1 1 1") + text(440, 568, 12, "Date", "B", "1 1 1")
        for r, row in enumerate((("15 000 km", "Oil, filter, washer fluid", "2020-03-11"), ("30 000 km", "Oil, air filter, brake fluid", "2021-04-02"), ("45 000 km", "Oil, tyres turned", "2022-03-28"), ("60 000 km", "Oil, spark plugs, brake fluid", "2023-05-16"), ("75 000 km", "Oil, wipers, cabin filter", "2024-04-09"))):
            p += box(50, 534 - r * 26, 495, 26, pale if r % 2 else "1 1 1") + text(60, 542 - r * 26, 11.5, row[0]) + text(220, 542 - r * 26, 11.5, row[1]) + text(440, 542 - r * 26, 11.5, row[2])
        p += lines(50, 390, 19, 12.2, STORY[::-1]) + "1.2 w %s RG 60 90 m 180 210 300 40 420 170 c 460 210 500 200 535 180 c S\n" % blue + text(290, 40, 10, "%d / %d" % (k, n), "R", "0.45 0.5 0.6")
        pages.append(p)
    return make(pages, [photo] if photo else [])


def insurance():
    ink = "0.45 0.12 0.16"
    p = box(50, 770, 26, 26, ink) + text(86, 777, 20, "Harbour Mutual", "B", ink) + text(50, 715, 22, "Motor insurance certificate", "B") + box(50, 702, 495, 1.5, ink)
    for i, (a, b) in enumerate((("Policy", "HM 20-4417-A"), ("Holder", "Anna Example"), ("Vehicle", "XC40, registered ABC 123"), ("Cover", "Third party, fire, theft, glass"), ("Valid", "1 January 2026 to 31 December 2026"), ("Assistance", "+00 000 000 00"))):
        p += box(50, 655 - i * 30, 495, 30, "0.97 0.95 0.95" if i % 2 else "1 1 1") + text(60, 665 - i * 30, 12, a, "B") + text(190, 665 - i * 30, 12, b)
    p += text(50, 440, 15, "After an accident", "B", ink) + lines(50, 414, 19, 12.2, ("1. Stop, switch on the hazard lights, and put on the vest.", "2. Help who is hurt, and call the emergency number.", "3. Take pictures of the place, the cars and their plates.", "4. Fill in the accident report with the other driver.", "5. Call us within three days."))
    q = text(50, 770, 22, "What is covered", "B", ink) + box(50, 757, 495, 1.5, ink) + lines(50, 725, 19, 12.2, STORY * 3)
    return make([p, q])


def locked(): return make([text(50, 700, 20, "Secret")], trailer="/ID[<00112233445566778899aabbccddeeff><00112233445566778899aabbccddeeff>]/Encrypt<</Filter/Standard/V 1/R 2/P -4/O<%s>/U<%s>>>" % ("5a" * 32, "a5" * 32))
def colours(n, junk=0):
    """n pages, each of one colour that says which it is, with a black corner at its top left"""
    return make([box(0, 0, 400, 300, "%.3f %.3f 0.5" % ((k % 16) / 15, k // 16 / 15)) + box(0, 270, 40, 30, "0 0 0") for k in range(n)], junk=junk, size=(400, 300))
