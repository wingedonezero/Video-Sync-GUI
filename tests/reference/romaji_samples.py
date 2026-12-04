"""Made JMdict files for the romaji reference (gen_romaji.py) and its test
(test_romaji.py): a large one is written from a few numbers, so that it need
not be kept in the reference data.
"""

import gzip
import io
import random

KANA = "あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみむめもやゆよらりるれろわをんがぎぐげござじずぜぞだぢづでどばびぶべぼぱぴぷぺぽ"
SMALL = "ゃゅょっー"
KATAKANA = "アイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワヲンガギグゲゴザジズゼゾダヂヅデドバビブベボパピプペポ"


def large_xml(entries: int, seed: int) -> str:
    """A JMdict of `entries` entries, each with one or two readings of two to seven kana."""
    rng = random.Random(seed)
    out = ['<?xml version="1.0" encoding="UTF-8"?>\n<JMdict>\n']
    for number in range(entries):
        readings = []
        for _ in range(rng.choice((1, 1, 2))):
            letters = rng.choice((KANA, KATAKANA))
            word = "".join(rng.choice(letters + SMALL) if i else rng.choice(letters) for i in range(rng.randint(2, 7)))
            readings.append(f"<r_ele><reb>{word}</reb></r_ele>")
        out.append(f"<entry><ent_seq>{1000000 + number}</ent_seq>{''.join(readings)}<sense><gloss>word {number}</gloss></sense></entry>\n")
    out.append("</JMdict>\n")
    return "".join(out)


def gzipped(data: bytes) -> bytes:
    """The bytes as a gzip file (no time and no name in it, so the same every time)."""
    held = io.BytesIO()
    with gzip.GzipFile(fileobj=held, mode="wb", mtime=0) as packed:
        packed.write(data)
    return held.getvalue()


def cache_bytes(case: dict) -> bytes:
    """The JMdict_e.gz of a case: "xml" (a text, gzipped), "recipe" (a large one), or "bytes" (as they are, base64)."""
    import base64
    if "xml" in case:
        return gzipped(case["xml"].encode("utf-8"))
    if "recipe" in case:
        return gzipped(large_xml(case["recipe"]["entries"], case["recipe"]["seed"]).encode("utf-8"))
    return base64.b64decode(case["bytes"])
