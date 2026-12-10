"""Resistance 2 -> out/r2/compendium.json + out/r2/img/*.png

Sources (player's own files):
  packed/game/global_cached.psarc
    built/game/core_text_tags.<lang>.pkg   IGHW text table: sec 0x70 = u32[N] tag-ID -> 24-bit text key,
                                           12-byte entries {key, ~0, stroff}, UTF-8 string blob
    scaleform/intelviewer.swf              AVM1 literal arrays: SPIntelArray / coopIntelArray (tag names)
    data/configs/weapon.csv                designer weapon config (Player/NPC/MP/COOP columns)
    built/tuids/<3>/<16>/header.dat+texel.dat  textures (IGHW sec 0x5200 records, sec 0x5300 texel data)
  game/EBOOT.elf (decrypted)               static tag-name hash table (djb2-xor) -> u16 tag ID
"""
import argparse
import csv
import io
import struct
import sys
import time
from pathlib import Path

from common import djb2x, tag_table, Psarc, text_table, ighw_sections, parse_tex_records, decode_tex, fmt_name, save_png, write_json
from avm1 import swf_assignments

ROOT = str(Path(__file__).resolve().parents[2])
PSARC = ROOT + r"\gamefiles\PS3_GAME\USRDIR\packed\game\global_cached.psarc"
EBOOT = ROOT + r"\game\EBOOT.elf"

# font private-use glyphs (project/stubs.cpp)
GLYPHS = {0xE102: "R1", 0xE103: "R2", 0xE104: "Triangle", 0xE105: "Circle", 0xE106: "Cross", 0xE107: "L1",
          0xE108: "L2", 0xE109: "Square", 0xE10A: "Right", 0xE10B: "Up", 0xE10C: "Down", 0xE10D: "Right",
          0xE10E: "Cross", 0xE10F: "Circle", 0xE111: "Left", 0xE114: "L2", 0xE115: "R3", 0xE116: "Down",
          0xE001: "Circle", 0xE002: "Square", 0xE003: "Cross", 0xE004: "Triangle", 0xE005: "Select",
          0xE006: "Start", 0xE007: "L1", 0xE008: "L2", 0xE009: "L3", 0xE00B: "R1", 0xE00C: "R2", 0xE00D: "R3",
          0xE00F: "Up", 0xE010: "Down", 0xE011: "Left", 0xE012: "Right"}

# Intel "weapon card" textures, identified visually (printed weapon name on the card). tuid, record 0.
WEAPON_CARDS = {"MAGNUM": "f59a9d3f009b8d29", "CARBINE": "1885694b009b8e17", "BULLSEYEM2": "49d42043009b8045",
                "BELLOCK": "81f9ab01009b7fac", "FAREYE": "3e28b31c009b8dae", "LAARK": "1a32d24d009b8dfc",
                "AUGERM2": "c3a71690009b7fc6", "PULSECANNON": "968995b5009b8e4e", "ROSSMORE": "cc3e55e3009b8e65",
                "SPLICER": "ef302f84009b8ed4", "MARKSMAN": "8e416f9f009b8e2f", "WRAITH": "1d49319e009b8eed",
                "PHOENIX": "e3d34929009b8f03", "FRAGGRENADE": "def8ce2d009b8069", "AFGRENADE": "36653df2009b7f62",
                "HEDGEHOG": "d8b9d810009b8d93", "SPIDER": "04921a33009b8ebb", "PROXIMITYMINE": "246aae46009b8f16"}
# SP intel document art: 20 tuids with consecutive asset ids 009b9155..009b93ad, matched visually.
DOC_ART = {"FLEETREPORT": "3b08cdd3009b9155", "PROJECTABRAHAM": "1e8a9220009b9169",
           "CAPELLIINCIDENT": "af84ad94009b917c", "CAPEMILJACK": "8e70ea4e009b91b3", "HALEMILJACK": "15321991009b91f6",
           "HAWTMILJACK": "0a9a0132009b920d", "IPACK": "efe98c3b009b9222", "PARKERLETTER": "76fe4801009b923d",
           "WARNMILJACK": "8fc3302a009b9250", "LDPNEWSPAPER": "3296eb58009b9268",
           "SPINNERTELEGRAM": "06c046c0009b928e", "GRACENEWSPAPER": "27c5822c009b92a7",
           "TOWERTELEGRAM": "54506926009b92bb", "WARNERLETTER": "e7f12b86009b92d4",
           "JOURNALDAED": "f8d7cc81009b92ef", "JOURNALINHIB": "3382da7f009b9309", "DAEDMILJACK": "b9456a72009b9322",
           "SRPAALIENTECH": "044cebe5009b936c", "MALIKOVPERSONAL": "04e6bbd2009b938e",
           "MEMOTOBLAKE": "e1eb5956009b93ad"}
# intel weapon tag -> weapon.csv block (WPN_TYPE_* enum names in EBOOT). confidence: high unless noted
WEAPON_CSV = {"MAGNUM": "Magnum", "CARBINE": "Rifle", "BULLSEYEM2": "MediumAlienRifle", "BELLOCK": "GrenadeLauncher",
              "FAREYE": "SniperRifle", "LAARK": "RocketLauncher", "AUGERM2": "AdvHybridRifle",
              "PULSECANNON": "BruteGun", "ROSSMORE": "Shotgun", "SPLICER": "SawGun", "MARKSMAN": "Sharpshooter",
              "WRAITH": "Minigun", "PHOENIX": "LeechGun", "FRAGGRENADE": "HumanGrenade",
              "AFGRENADE": "AirFuelGrenade", "HEDGEHOG": "SpikedGrenade", "SPIDER": "SpiderGrenade",
              "PROXIMITYMINE": "ProximityMine"}
CSV_CONF = {"AUGERM2": "medium", "PULSECANNON": "medium", "BELLOCK": "medium"}
STAT_KEYS = ["Damage", "AltDamage", "DamageRadius", "HeadshotDamageMultiplier", "FireRate", "AltFireRate", "ClipSize",
             "AltClipSize", "MaxClips", "ReloadTime", "Speed", "MinRange", "MaxRange", "Inaccuracy", "Zoom1", "Zoom2"]
# Enemy names exist only as stat labels ("<name> kills", "Deaths by <name>"); no bestiary text in R2.
ENEMY_STAT_NAMES = ["Grim", "Leaper", "Hybrid", "Titan", "Chameleon", "Stalker", "Hunter Drone", "Attack Drone",
                    "Mother Spinner", "Goliath", "Kraken", "Leviathan", "Daedalus"]


def clean(s):
    if s is None:
        return None
    s = "".join(("[%s]" % GLYPHS[ord(c)]) if ord(c) in GLYPHS else c for c in s)
    return s.replace("\r\n", "\n").strip()


def weapon_stats(raw):
    rows = list(csv.reader(io.StringIO(raw.decode("latin1"))))
    W, cur = {}, None
    for r in rows:
        if r and r[0] and r[0] != "Weapon:" and len(r) > 3 and r[3] == "Player":
            cur = r[0]
            W[cur] = {}
        elif cur and len(r) > 3 and r[1]:
            W[cur][r[1]] = dict(zip(["player", "npc", "multiplayer", "coop", "coop_npc"], r[3:8]))
    return W


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--psarc", default=PSARC)
    ap.add_argument("--eboot", default=EBOOT)
    ap.add_argument("--lang", default="us")
    ap.add_argument("--out", default=str(Path(__file__).parent / "out" / "r2"))
    a = ap.parse_args()
    t0 = time.time()
    out = Path(a.out)
    ps = Psarc(a.psarc)

    pkg = ps.read("built/game/core_text_tags.%s.pkg" % a.lang)
    secs = ighw_sections(pkg)
    off0 = struct.unpack_from(">I", pkg, 0x24)[0]  # first section = tag-ID -> key array
    n_ids = struct.unpack_from(">I", pkg, 0x28)[0] // 4
    id2key = struct.unpack_from(">%dI" % n_ids, pkg, off0)
    strings = {k: s for k, s, *_ in text_table(pkg)}
    hmap, table_off = tag_table(open(a.eboot, "rb").read(), n_ids)

    def T(tag):
        i = hmap.get(djb2x(tag))
        if i is None or not id2key[i]:
            return None, None
        k = id2key[i]
        return "%06x" % k, clean(strings.get(k))

    assert T("LOBBY_OPTION_NEWGAME")[1] == "New Game", "tag table verification failed"

    A = {}
    for k, v in swf_assignments(ps.read("scaleform/intelviewer.swf")):
        A.setdefault(k, v)
    sp, thumbs = A["SPIntelArray"], A["SPIntelThumbnailArray"]

    img_dir = out / "img"
    saved = {}

    def tex(tuid, rec=0, kind="tex"):
        if (tuid, rec) in saved:
            return saved[(tuid, rec)]
        base = "built/tuids/%s/%s/" % (tuid[:3], tuid)
        hdr, texel = ps.read(base + "header.dat"), ps.read(base + "texel.dat")
        r = parse_tex_records(hdr, 0x5200)[rec]
        data_off = ighw_sections(texel)[0x5300][0][0] + r["offset"]
        rgba = decode_tex(texel[data_off:], r["w"], r["h"], r["gcm"], r["pitch"])
        fn = "%s_%s_%d.png" % (kind, tuid, rec)
        save_png(rgba, img_dir / fn)
        saved[(tuid, rec)] = {"file": "img/" + fn, "source": base, "tuid": tuid, "record": rec, "w": r["w"],
                              "h": r["h"], "format": fmt_name(r["gcm"])}
        return saved[(tuid, rec)]

    stats = weapon_stats(ps.read("data/configs/weapon.csv"))

    weapons = []
    for i, (tt, td) in enumerate(sp[:18]):
        wid = tt[len("INTEL_TITLE_"):]
        nk, name = T(tt)
        dk, desc = T(td)
        w = {"id": wid, "name": name, "name_tag": tt, "name_key": nk, "description": desc, "description_tag": td,
             "description_key": dk, "thumbnail": thumbs[i] if i < len(thumbs) else None}
        if desc and "\nPress" in desc:
            lore, _, how = desc.partition("\nPress")
            w["lore"], w["controls"] = lore.strip(), ("Press" + how).strip()
        if wid in WEAPON_CARDS:
            w["image"] = tex(WEAPON_CARDS[wid], 0, "weapon")
        blk = WEAPON_CSV.get(wid)
        if blk in stats:
            w["stats_block"] = blk
            w["stats_block_confidence"] = CSV_CONF.get(wid, "high")
            w["stats"] = {k: stats[blk][k] for k in STAT_KEYS if k in stats[blk]}
        weapons.append(w)

    def document(tags):
        parts, title, date, rows = [], None, None, []
        pend = None
        for t in tags:
            kind = t.split("_")[1]
            k, s = T(t)
            parts.append({"tag": t, "kind": kind, "key": k, "text": s})
            if s is None:
                continue
            if kind == "TITLE" and title is None:
                title = s
            if kind == "DATE" and date is None:
                date = s
        lines = []
        for p in parts:
            if p["text"] is None:
                continue
            if p["kind"] == "LABEL":
                pend = p["text"]
                continue
            if pend is not None:
                lines.append("%s %s" % (pend, p["text"]))
                pend = None
            else:
                lines.append(p["text"])
        if pend:
            lines.append(pend)
        return {"title": title, "date": date, "parts": parts, "text": "\n\n".join(lines),
                "missing_parts": [p["tag"] for p in parts if p["text"] is None]}

    intel = []
    for i, tags in enumerate(sp[18:], 18):
        d = document(tags)
        doc_id = tags[0].split("_")[2]
        if not d["title"]:
            d["title"] = d["parts"][0]["text"].split("\n")[0] if d["parts"][0]["text"] else doc_id
        e = {"campaign": "single-player", "index": i, "id": doc_id, "thumbnail": thumbs[i] if i < len(thumbs) else None}
        e.update(d)
        if doc_id in DOC_ART:
            e["image"] = tex(DOC_ART[doc_id], 0, "doc")
        intel.append(e)

    # coopSectionArray: [after_index, location tag]; header precedes item after_index+1 (medium confidence)
    csec = sorted((int(x), T(lbl)[1] or lbl) for x, lbl in A.get("coopSectionArray", []))
    for i, tags in enumerate(A.get("coopIntelArray", [])):
        d = document(tags)
        loc = None
        for start, name in csec:
            if i > start:
                loc = name
        e = {"campaign": "co-op", "index": i, "id": tags[0].split("_")[2], "location": loc}
        e.update(d)
        if not e["title"]:
            e["title"] = (d["parts"][0]["text"] or e["id"]).split("\n")[0]
        intel.append(e)

    enemies = []
    for nm in ENEMY_STAT_NAMES:
        labels = [{"key": "%06x" % k, "text": s} for k, s in strings.items()
                  if s in ("%s kills" % nm, "Deaths by %s" % nm, "%s kills by secondary fire" % nm)]
        enemies.append({"name": nm, "description": None, "image": None, "stat_labels": labels})

    comp = {"game": "Resistance 2", "lang": a.lang, "weapons": weapons, "enemies": enemies, "intel": intel,
            "sp_sections_raw": {"SPSectionArray": A.get("SPSectionArray"), "SPSectionIndexes": A.get("SPSectionIndexes"),
                                "note": "chapter mapping of SP intel not decoded (labels 'Prologue'/'Ch.' formatted in code)"},
            "enemies_note": "R2 has no bestiary text; enemy names come from campaign stat labels only.",
            "tag_table_eboot_offset": table_off}
    write_json(out / "compendium.json", comp)
    print("weapons %d enemies %d intel %d (sp %d, coop %d) images %d  %.1fs" % (
        len(weapons), len(enemies), len(intel), len(sp) - 18, len(A.get("coopIntelArray", [])), len(saved),
        time.time() - t0))


if __name__ == "__main__":
    sys.exit(main())
