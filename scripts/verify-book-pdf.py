"""Проверка R4 по сохранённому сборнику, двум PDF и снимкам предпросмотра.

Инструментарий запускается отдельно от игры. pypdf читает структуру и команды PDF,
PyMuPDF растеризует весь документ, Pillow сравнивает снимок с независимым выводом.
"""

import argparse
from dataclasses import dataclass
import math
from pathlib import Path

import pymupdf
from PIL import Image, ImageChops, ImageFilter, ImageStat
from pypdf import PdfReader
from pypdf.generic import ContentStream


POINTS_PER_MM = 72 / 25.4
MM_TOLERANCE = 0.024
IDENTITY = (1, 0, 0, 1, 0, 0)
SPACE = b" \t\r\n\f\v"


def require(condition, detail):
    if not condition:
        raise ValueError(detail)


class RecordReader:
    """Читает бинарный хвост и строки std::quoted файла книги версии 1."""

    def __init__(self, path):
        header, payload = path.read_bytes().split(b"\n", 1)
        signature, kind, version, checksum = header.split()
        require((signature, kind, version) == (b"GRIDELIUM", b"BOOK", b"1"),
                f"{path} is not a version-1 workbook")
        actual = 2166136261
        for byte in payload:
            actual = ((actual ^ byte) * 16777619) & 0xFFFFFFFF
        require(actual == int(checksum), f"Bad workbook checksum: {path}")
        self.payload = payload
        self.offset = 0

    def whitespace(self):
        while self.offset < len(self.payload) and self.payload[self.offset] in SPACE:
            self.offset += 1

    def word(self):
        self.whitespace()
        start = self.offset
        while self.offset < len(self.payload) and self.payload[self.offset] not in SPACE:
            self.offset += 1
        require(self.offset > start, "Missing workbook field")
        return self.payload[start:self.offset].decode("utf-8")

    def integer(self):
        return int(self.word())

    def real(self):
        number = float(self.word())
        require(math.isfinite(number), "Nonfinite workbook coordinate")
        return number

    def text(self):
        self.whitespace()
        require(self.payload[self.offset:self.offset + 1] == b'"', "Missing quoted workbook text")
        self.offset += 1
        value = bytearray()
        while self.offset < len(self.payload):
            byte = self.payload[self.offset]
            self.offset += 1
            if byte == ord('"'):
                return value.decode("utf-8")
            if byte == ord("\\"):
                require(self.offset < len(self.payload), "Truncated escape in workbook text")
                byte = self.payload[self.offset]
                self.offset += 1
            value.append(byte)
        raise ValueError("Unterminated workbook text")

    def bytes(self, count):
        require(count >= 0 and self.payload[self.offset:self.offset + 1] == b"\n",
                "Invalid workbook asset boundary")
        start = self.offset + 1
        end = start + count
        require(self.payload[end:end + 1] == b"\n", "Truncated workbook asset")
        self.offset = end + 1
        return self.payload[start:end]

    def end(self):
        self.whitespace()
        return self.offset == len(self.payload)


@dataclass(frozen=True)
class Box:
    x: float
    y: float
    width: float
    height: float
    angle: float

    def to_page(self, x, y):
        center = complex(self.x + self.width / 2, self.y + self.height / 2)
        angle = math.radians(self.angle)
        return center + complex(x - self.width / 2, y - self.height / 2) * complex(
            math.cos(angle), math.sin(angle))

    def to_local(self, point):
        center = complex(self.x + self.width / 2, self.y + self.height / 2)
        angle = math.radians(self.angle)
        return (point - center) * complex(math.cos(angle), -math.sin(angle)) + complex(
            self.width / 2, self.height / 2)


@dataclass(frozen=True)
class Puzzle:
    side: int
    givens: str
    solution: str
    border: float
    block: float
    line: float
    gray: float
    numbered: bool
    caption: str


@dataclass(frozen=True)
class Text:
    value: str


@dataclass(frozen=True)
class Picture:
    asset: int
    opacity: float


@dataclass(frozen=True)
class Decoration:
    gray: float
    stroke: float


@dataclass(frozen=True)
class Object:
    box: Box
    data: Puzzle | Text | Picture | Decoration


@dataclass(frozen=True)
class Asset:
    width: int
    height: int
    gray_alpha: bytes


@dataclass(frozen=True)
class Book:
    width: int
    height: int
    margin: float
    pages: list[list[Object]]
    assets: dict[int, Asset]


def read_object(reader, schema):
    reader.integer()
    box = Box(*(reader.real() for _ in range(5)))
    kind = reader.integer()
    if kind == 0:
        side = reader.integer() if schema == 2 else 9
        require(side in (9, 12, 16), "Unsupported Sudoku format")
        for _ in range(3):
            reader.integer()
        givens, solution = reader.word(), reader.word()
        widths = [reader.real() for _ in range(4)]
        for _ in range(3):
            reader.real()
        reader.integer()
        reader.integer()
        data = Puzzle(side, givens, solution, *widths, bool(reader.integer()), reader.text())
        validate_solution(data)
    elif kind == 1:
        reader.real()
        reader.real()
        reader.integer()
        reader.integer()
        data = Text(reader.text())
    elif kind == 2:
        data = Picture(reader.integer(), reader.real())
    elif kind == 3:
        reader.integer()
        data = Decoration(reader.real(), reader.real())
    else:
        raise ValueError(f"Unsupported object type {kind}")
    return Object(box, data)


def validate_solution(puzzle):
    side = puzzle.side
    rows, columns = blocks(side)
    require(len(puzzle.givens) == len(puzzle.solution) == side**2, "Incomplete Sudoku board")
    require(all(given in ("0", answer) for given, answer in zip(puzzle.givens, puzzle.solution)),
            "A saved given differs from the solution")
    digits = set("123456789abcdefg"[:side])
    for index in range(side):
        row, col = divmod(index, side // columns)
        block = [puzzle.solution[(rows * row + y) * side + columns * col + x]
                 for y in range(rows) for x in range(columns)]
        require(set(puzzle.solution[index * side:(index + 1) * side]) == digits
                and set(puzzle.solution[index::side]) == digits and set(block) == digits,
                "The stored solution violates row, column or block rules")


def blocks(side):
    return {9: (3, 3), 12: (3, 4), 16: (4, 4)}[side]


def read_book(path):
    reader = RecordReader(path)
    schema = reader.integer()
    require(schema in (1, 2) and reader.integer() > 0, "Unknown workbook schema or revision")
    identity = reader.word()
    require(len(identity) == 32 and all(c in "0123456789abcdef" for c in identity), "Invalid workbook identity")
    reader.text()
    orientation = reader.integer()
    require(orientation in (0, 1), "Unknown workbook orientation")
    width, height = (210, 297) if orientation == 0 else (297, 210)
    margin = reader.real()
    reader.integer()
    reader.integer()
    page_count = reader.integer()
    require(1 <= page_count <= 50, "Unexpected workbook page count")
    pages = []
    for _ in range(page_count):
        reader.integer()
        reader.integer()
        reader.real()
        count = reader.integer()
        require(0 <= count <= 46, "Unexpected page object count")
        pages.append([read_object(reader, schema) for _ in range(count)])
    assets = {}
    asset_count = reader.integer()
    require(0 <= asset_count <= 500, "Unexpected asset count")
    for _ in range(asset_count):
        asset_id, w, h, length = (reader.integer() for _ in range(4))
        require(0 < w <= 4096 and 0 < h <= 4096 and length == w * h * 2, "Invalid image resource geometry")
        require(asset_id not in assets, "Duplicate image resource")
        assets[asset_id] = Asset(w, h, reader.bytes(length))
    require(reader.end(), "Unexpected bytes after workbook record")
    return Book(width, height, margin, pages, assets)


def transform(matrix, x, y):
    a, b, c, d, e, f = matrix
    return complex(a * x + c * y + e, b * x + d * y + f)


def concatenate(current, change):
    a, b, c, d, e, f = change
    origin = transform(current, e, f)
    horizontal = transform(current, a, b) - transform(current, 0, 0)
    vertical = transform(current, c, d) - transform(current, 0, 0)
    return horizontal.real, horizontal.imag, vertical.real, vertical.imag, origin.real, origin.imag


@dataclass(frozen=True)
class StrokeEvent:
    edges: list[tuple[complex, complex]]
    width: float
    gray: float


@dataclass(frozen=True)
class GlyphEvent:
    text: str
    points: list[complex]


@dataclass(frozen=True)
class PictureEvent:
    image: object
    corners: tuple[complex, ...]
    opacity: float


def actual_text(item):
    value = item.get("/ActualText")
    if isinstance(value, bytes):
        return value.decode("utf-16")
    return None if value is None else str(value)


def page_events(reader, page):
    """Читает команды с текущей PDF-матрицей и переводит их в миллиметры A4."""
    contents = ContentStream(page["/Contents"], reader)
    resources = page["/Resources"]
    height = float(page.mediabox.height)
    current = IDENTITY
    gray, width, opacity = 0.0, 1.0, 1.0
    stack = []
    events = []
    points, edges = [], []
    contour_start = previous = None
    marked = None
    glyph = []
    page_clip = False

    def point(x, y):
        mapped = transform(current, float(x), float(y))
        return complex(mapped.real / POINTS_PER_MM, (height - mapped.imag) / POINTS_PER_MM)

    for operands, op in contents.operations:
        if op == b"q":
            stack.append((current, gray, width, opacity))
        elif op == b"Q":
            current, gray, width, opacity = stack.pop()
        elif op == b"cm":
            current = concatenate(current, tuple(map(float, operands)))
        elif op == b"w":
            width = float(operands[0]) * abs(complex(current[0], current[1])) / POINTS_PER_MM
        elif op == b"G":
            gray = float(operands[0])
        elif op == b"gs":
            opacity = float(resources["/ExtGState"][operands[0]].get("/ca", 1))
        elif op == b"Do":
            source = resources["/XObject"][operands[0]]
            require(source.get("/Subtype") == "/Image", "Unexpected non-image XObject in workbook stream")
            events.append(PictureEvent(source, (point(0, 1), point(1, 1), point(1, 0), point(0, 0)), opacity))
        elif op == b"BDC":
            require(marked is None, "Nested marked text was unexpected")
            marked = actual_text(operands[1])
            glyph = []
        elif op == b"EMC":
            require(marked is not None and glyph, "The ActualText span is missing painted vector glyphs")
            events.append(GlyphEvent(marked, glyph))
            marked = None
        elif op in (b"m", b"l"):
            target = point(*operands)
            points.append(target)
            if op == b"m":
                contour_start = target
            elif previous is not None:
                edges.append((previous, target))
            previous = target
        elif op == b"c":
            cubic = [point(*operands[i:i + 2]) for i in range(0, len(operands), 2)]
            points.extend(cubic)
            previous = cubic[-1]
        elif op == b"h":
            if previous is not None and contour_start is not None and previous != contour_start:
                edges.append((previous, contour_start))
            previous = contour_start
        elif op == b"re":
            x, y, w, h = map(float, operands)
            points = [point(x, y), point(x + w, y), point(x + w, y + h), point(x, y + h)]
        elif op in (b"W", b"W*"):
            page_clip |= (len(points) == 4 and close(min(p.real for p in points), 0)
                          and close(max(p.real for p in points), float(page.mediabox.width) / POINTS_PER_MM)
                          and close(min(p.imag for p in points), 0)
                          and close(max(p.imag for p in points), height / POINTS_PER_MM))
        elif op in (b"BT", b"Tj", b"TJ"):
            raise ValueError("Workbook glyphs must be vector outlines independent of client fonts")
        elif op in (b"S", b"s", b"B", b"B*", b"b", b"b*", b"f", b"f*", b"F", b"n"):
            if op in (b"S", b"s", b"B", b"B*", b"b", b"b*"):
                require(edges, "A claimed vector stroke has no physical edges")
                events.append(StrokeEvent(edges, width, gray))
            if marked is not None and op in (b"f", b"f*", b"F"):
                glyph.extend(points)
            points, edges = [], []
            contour_start = previous = None
    require(not stack and marked is None and page_clip, "Missing A4 clipping or unbalanced PDF graphics state")
    return events


def close(first, second, tolerance=MM_TOLERANCE):
    return abs(first - second) <= tolerance


def same_edges(observed, expected):
    if len(observed) != len(expected):
        return False
    left = observed.copy()
    for a, b in expected:
        index = next((i for i, (x, y) in enumerate(left)
                      if (close(a, x) and close(b, y)) or (close(a, y) and close(b, x))), None)
        if index is None:
            return False
        left.pop(index)
    return True


class EventReader:
    def __init__(self, events, description):
        self.events = events
        self.description = description
        self.offset = 0

    def pop(self, kind, label, condition=lambda _: True):
        while self.offset < len(self.events):
            event = self.events[self.offset]
            self.offset += 1
            if not isinstance(event, kind):
                require(isinstance(event, StrokeEvent), f"{self.description}: unexpected object before {label}")
                continue
            if condition(event):
                return event
            require(isinstance(event, StrokeEvent), f"{self.description}: {label}: unexpected {event}")
        raise ValueError(f"{self.description}: missing {label}")

    def glyph(self, expected):
        return self.pop(GlyphEvent, f"text {expected!r}", lambda item: item.text == expected)

    def finish(self):
        require(all(isinstance(event, StrokeEvent) for event in self.events[self.offset:]),
                f"{self.description}: unexpected text or image after model objects")


def inside_box(box, points, slack=0.1):
    return all(-slack <= local.real <= box.width + slack and -slack <= local.imag <= box.height + slack
               for local in map(box.to_local, points))


def verify_grid(events, box, puzzle, digits, number):
    step = box.width / puzzle.side
    horizontal = lambda axis: (box.to_page(0, axis), box.to_page(box.width, axis))
    vertical = lambda axis: (box.to_page(axis, 0), box.to_page(axis, box.height))
    rows, columns = blocks(puzzle.side)
    inner, block = [], []
    for line in range(1, puzzle.side):
        (inner if line % rows else block).append(horizontal(line * step))
        (inner if line % columns else block).append(vertical(line * step))
    border = [horizontal(0), vertical(box.width), horizontal(box.height), vertical(0)]
    for name, edges, width in [("cell lines", inner, puzzle.line), ("block lines", block, puzzle.block),
                               ("grid border", border, puzzle.border)]:
        events.pop(StrokeEvent, f"puzzle {number} {name}",
                   lambda item: close(item.width, width) and close(item.gray, puzzle.gray, 0.0011)
                   and same_edges(item.edges, edges))
    for cell, digit in enumerate(digits):
        if digit == "0":
            continue
        row, column = divmod(cell, puzzle.side)
        placed = events.glyph(str("0123456789abcdefg".index(digit)))
        relative = [box.to_local(point) for point in placed.points]
        require(all(column * step - 0.1 <= point.real <= (column + 1) * step + 0.1
                    and row * step - 0.1 <= point.imag <= (row + 1) * step + 0.1 for point in relative),
                f"Puzzle {number}: digit {digit} lies outside cell {cell + 1}")
    caption = puzzle.caption
    if puzzle.numbered:
        caption = str(number) + (f"  {caption}" if caption else "")
    if caption.strip():
        placed = events.glyph(caption)
        local = [box.to_local(point) for point in placed.points]
        require(min(point.imag for point in local) >= box.height + 0.9,
                f"Puzzle {number}: caption shifted into the grid")


def verify_image(events, box, picture, asset):
    observed = events.pop(PictureEvent, "placed grayscale image")
    expected = tuple(box.to_page(x, y) for x, y in [(0, 0), (box.width, 0), (box.width, box.height), (0, box.height)])
    require(all(close(a, b) for a, b in zip(observed.corners, expected)), "Image corners moved relative to its millimetre rectangle")
    require(close(observed.opacity, picture.opacity, 0.001), "Image opacity changed")
    image = observed.image
    require(image.get("/ColorSpace") == "/DeviceGray" and image.get("/BitsPerComponent") == 8
            and (image.get("/Width"), image.get("/Height")) == (asset.width, asset.height),
            "Wrong raster colour model or resolution")
    require(image.get_data() == asset.gray_alpha[::2], "The PDF raster differs from the stored grayscale pixels")
    alpha = asset.gray_alpha[1::2]
    if any(value != 255 for value in alpha):
        require("/SMask" in image, "Translucent imported pixels lost their PDF mask")
        mask = image["/SMask"]
        require(mask.get("/ColorSpace") == "/DeviceGray"
                and (mask.get("/Width"), mask.get("/Height")) == (asset.width, asset.height)
                and mask.get_data() == alpha, "The PDF soft mask differs from the workbook alpha")


def answers(book, puzzle_list):
    if not puzzle_list:
        return []
    boxes = []
    if len(puzzle_list) == 1:
        boxes.append([Box((book.width - 90) / 2, 57, 90, 90, 0)])
    else:
        margin = max(book.margin, 8)
        gutter = 5
        portrait = book.width < book.height
        readable = max(42, max(puzzle.side for puzzle in puzzle_list) * 4)
        columns = max(1, min(3 if portrait else 4, int((book.width - 2 * margin + gutter) / (readable + gutter))))
        rows = max(1, min(4 if portrait else 3, int((book.height - 2 * margin + gutter) / (readable + gutter + 6))))
        width = (book.width - 2 * margin - (columns - 1) * gutter) / columns
        height = (book.height - 2 * margin - (rows - 1) * gutter) / rows
        side = min(width, height - 6)
        capacity = columns * rows
        for start in range(0, len(puzzle_list), capacity):
            sheet_count = min(capacity, len(puzzle_list) - start)
            sheet = []
            for index in range(sheet_count):
                row, column = divmod(index, columns)
                sheet.append(Box(margin + column * (width + gutter) + (width - side) / 2,
                                 margin + row * (height + gutter) + (height - side - 6) / 2, side, side, 0))
            boxes.append(sheet)
    result = []
    count = 0
    for sheet in boxes:
        objects = []
        for box in sheet:
            puzzle = puzzle_list[count]
            answer = puzzle.solution
            objects.append(Object(box, Puzzle(puzzle.side, answer, answer, 0.42, 0.28, 0.13, 0, True, "")))
            count += 1
        result.append(objects)
    return result


def validate_pdf(path, book, additional):
    with path.open("rb") as stream:
        reader = PdfReader(stream, strict=True)
        model_pages = book.pages + additional
        require(len(reader.pages) == len(model_pages), f"{path.name}: {len(reader.pages)} pages, expected {len(model_pages)}")
        number = 0
        counters = {"puzzles": 0, "pictures": 0, "captions": 0, "decorations": 0}
        for index, (page, objects) in enumerate(zip(reader.pages, model_pages), 1):
            require(all(close(float(actual), expected, 0.008) for actual, expected in zip(
                page.mediabox, (0, 0, book.width * POINTS_PER_MM, book.height * POINTS_PER_MM))),
                f"{path.name} page {index}: MediaBox is not physical A4")
            require(page.rotation == 0 and float(page.get("/UserUnit", 1)) == 1,
                    "Orientation and physical scale must be represented by MediaBox")
            if index == len(book.pages) + 1:
                number = 0
            events = EventReader(page_events(reader, page), f"{path.name} page {index}")
            for item in objects:
                data = item.data
                if isinstance(data, Puzzle):
                    number += 1
                    verify_grid(events, item.box, data, data.givens, number)
                    counters["puzzles"] += 1
                elif isinstance(data, Text) and data.value.strip():
                    events.glyph(data.value)
                    counters["captions"] += 1
                elif isinstance(data, Picture):
                    verify_image(events, item.box, data, book.assets[data.asset])
                    counters["pictures"] += 1
                elif isinstance(data, Decoration):
                    events.pop(StrokeEvent, "placed decoration", lambda shape:
                               close(shape.gray, data.gray, 0.0011) and close(shape.width, data.stroke)
                               and inside_box(item.box, [point for edge in shape.edges for point in edge]))
                    counters["decorations"] += 1
            events.finish()
        print(f"{path.name}: {len(reader.pages)} A4 pages. {counters}")


def raster(page, output, dpi=144):
    scale = dpi / 72
    pixmap = page.get_pixmap(matrix=pymupdf.Matrix(scale, scale), colorspace=pymupdf.csGRAY, alpha=False)
    image = Image.frombytes("L", (pixmap.width, pixmap.height), pixmap.samples)
    image.save(output)
    return image


def crop_paper(path, aspect):
    rgb = Image.open(path).convert("RGB")
    r, g, b = rgb.split()
    colored = ImageChops.lighter(ImageChops.difference(r, g), ImageChops.difference(g, b))
    bright = r.point(lambda sample: 255 if sample >= 243 else 0)
    neutral = colored.point(lambda delta: 255 if delta <= 2 else 0)
    mask = ImageChops.multiply(bright, neutral)
    # Убираем отдельные глифы интерфейса, сохраняя границы светлого листа.
    box = mask.filter(ImageFilter.MinFilter(5)).getbbox()
    require(box is not None, f"{path.name}: no paper found")
    left, top, right, bottom = box
    crop = rgb.crop((left - 2, top - 2, right + 2, bottom + 2)).convert("L")
    require(crop.width >= 160 and abs(crop.width / crop.height - aspect) < 0.012,
            f"{path.name}: found {crop.width}×{crop.height}, not an A4 preview")
    return crop


def raster_bounds(box, book, width, height):
    positions = [box.to_page(x, y) for x, y in ((0, 0), (box.width, 0), (box.width, box.height), (0, box.height))]
    left = max(0, math.floor(min(point.real for point in positions) * width / book.width))
    top = max(0, math.floor(min(point.imag for point in positions) * height / book.height))
    right = min(width, math.ceil(max(point.real for point in positions) * width / book.width))
    bottom = min(height, math.ceil(max(point.imag for point in positions) * height / book.height))
    return left, top, right, bottom


def compare_raster(page, preview_path, book, objects, output, number):
    observed = crop_paper(preview_path, book.width / book.height)
    observed.save(output / f"preview-{number:02}-crop.png")
    transform = pymupdf.Matrix(observed.width / page.rect.width, observed.height / page.rect.height)
    pixels = page.get_pixmap(matrix=transform, colorspace=pymupdf.csGRAY, alpha=False)
    rendered = Image.frombytes("L", (pixels.width, pixels.height), pixels.samples)
    if rendered.size != observed.size:
        rendered = rendered.resize(observed.size, Image.Resampling.LANCZOS)
    rendered.save(output / f"preview-{number:02}-pdf.png")

    smooth = ImageFilter.GaussianBlur(2)
    difference = ImageChops.difference(observed.filter(smooth), rendered.filter(smooth))
    difference.point(lambda channel: min(255, 5 * channel)).save(output / f"preview-{number:02}-difference.png")
    mean = ImageStat.Stat(difference).mean[0]
    unmatched, residual = [], []
    regions = [raster_bounds(item.box, book, *observed.size) for item in objects]
    worst_region = 0
    for first, second in [(observed, rendered), (rendered, observed)]:
        # У двух растеризаторов разные субпиксельные штрихи и фильтры картинок.
        # Соседство в два пикселя допускает сдвиг сглаживания, а не пропуск объектов.
        minimum = second.filter(ImageFilter.MinFilter(5))
        maximum = second.filter(ImageFilter.MaxFilter(5))
        outliers = ImageChops.add(ImageChops.subtract(minimum, first), ImageChops.subtract(first, maximum))
        residual.append(ImageStat.Stat(outliers).mean[0])
        ink = first.point(lambda pixel: 255 if pixel < 192 else 0)
        allowed = minimum.point(lambda pixel: 255 if pixel < 227 else 0)
        missing = ImageChops.subtract(ink, allowed)
        dark = ink.histogram()[255]
        unmatched.append(missing.histogram()[255] / max(1, dark))
        for region in regions:
            if region[0] >= region[2] or region[1] >= region[3]:
                continue
            local_ink = ink.crop(region).histogram()[255]
            if local_ink >= 40:
                worst_region = max(worst_region, missing.crop(region).histogram()[255] / local_ink)
    measurements = (f"MAE {mean:.3f}/255, residual {max(residual):.3f}/255, unmatched ink {max(unmatched):.2%} "
                    f"global, {worst_region:.2%} per object")
    # Толщина полупиксельных линий меняет средний тон листа, особенно ответов.
    # Проверка совпадения формы использует двустороннее покрытие тёмных деталей.
    require(max(unmatched) < 0.065 and worst_region < 0.25,
            f"{preview_path.name}: preview differs from page {number}: {measurements}")
    print(f"{preview_path.name}: page {number}, {measurements}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--book", required=True, type=Path)
    parser.add_argument("--plain", required=True, type=Path)
    parser.add_argument("--answers", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--preview", action="append", default=[], metavar="PAGE=PNG",
                        help='Номер страницы PDF с ответами или "answer" для первого листа ответов')
    parser.add_argument("--require-rich-content", action="store_true",
                        help="Потребовать повёрнутое судоку, кириллицу, декор и импорт прозрачного растра")
    options = parser.parse_args()
    book = read_book(options.book)
    all_objects = [item for page in book.pages for item in page]
    puzzle_list = [item.data for item in all_objects if isinstance(item.data, Puzzle)]
    if options.require_rich_content:
        require(len(book.pages) > 1 and len(puzzle_list) > 1, "The fixture must be a multi-page book")
        require(any(isinstance(item.data, Puzzle) and abs(item.box.angle) >= 0.5 for item in all_objects),
                "Missing rotated Sudoku")
        require(any(isinstance(item.data, Text) and any("А" <= c <= "я" or c in "Ёё" for c in item.data.value)
                    for item in all_objects), "Missing Cyrillic text")
        require(any(isinstance(item.data, Decoration) for item in all_objects), "Missing decoration")
        require(any(isinstance(item.data, Picture) and any(alpha < 255 for alpha in book.assets[item.data.asset].gray_alpha[1::2])
                    for item in all_objects), "Missing positioned picture with source transparency")
    additional = answers(book, puzzle_list)
    validate_pdf(options.plain, book, [])
    validate_pdf(options.answers, book, additional)

    screenshots = {}
    for pair in options.preview:
        number, path = pair.split("=", 1)
        index = len(book.pages) + 1 if number == "answer" else int(number)
        require(index > 0 and index not in screenshots, f"Duplicate or invalid screenshot page: {index}")
        screenshots[index] = Path(path)
    options.output.mkdir(parents=True, exist_ok=True)
    all_pages = book.pages + additional
    for path, tag in [(options.plain, "plain"), (options.answers, "answers")]:
        with pymupdf.open(path) as pdf:
            if tag == "answers":
                require(not set(screenshots) - set(range(1, len(pdf) + 1)), "Preview page outside the PDF")
            for number, page in enumerate(pdf, 1):
                raster(page, options.output / f"{tag}-{number:02}.png")
                if tag == "answers" and number in screenshots:
                    compare_raster(page, screenshots[number], book, all_pages[number - 1], options.output, number)
    if not screenshots:
        print("Supply preview PNGs to run the raster comparison.")


if __name__ == "__main__":
    main()
