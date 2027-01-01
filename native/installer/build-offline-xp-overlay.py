from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import re
import struct
import sys


SOURCE_SHA256 = "2a464fadcf5e4a07de5a0eba2c16892b47656bacf96856b01323023057443330"
PATCH_OFFSET = 0x2460
ORIGINAL = bytes.fromhex("B9 01 AF 0E B9 01 B5 02 AE 15 AF 16 AF 17 A2 18 52 5A B9 02 B2 6C")

# RESET SKILL POINTS (v0.1.26): the Legacy Mode Skills screen, one screen for all 17 skills.
SKILLS_SOURCE_SHA256 = "af50e8d26571ccf3ac6855ae645b14fcd10484afecdde69b3c7b7aeae668a87a"
SKILLS_CLASS = "OffensiveDefensive"
RESET_LABEL = "RESET SKILL POINTS"
RESET_QUERY, RESET_COMMIT = 9000, 9001  # skill ids answered by the title (fnc_dlc_unlock.cpp)


def patch_skills(pack, aptdis, data, const):
    """Adds the reset to the class OffensiveDefensive: its init action is copied to the end of the
    movie with new code at three places and four new methods; everything else keeps its bytes."""
    u32 = pack.u32
    p32 = lambda v: struct.pack(">I", v)
    data, const = bytearray(data), bytearray(const)

    # The init action that defines the class.
    pointers = []
    movie = u32(const, 0x14)
    frames = u32(data, movie + 20)
    count, items_ptr = u32(data, frames), u32(data, frames + 4)
    consts = aptdis.Const(bytes(const))
    for k in range(count):
        item = u32(data, items_ptr + 4 * k)
        if u32(data, item) == 8:
            listing = []
            aptdis.disasm(bytes(data), consts, u32(data, item + 8), listing)
            if any(r.endswith(f"GetNamedMember '{SKILLS_CLASS}'") for r in listing[:4]):
                pointers.append((item + 8, listing))
    if len(pointers) != 1:
        raise ValueError("Unexpected Skills screen: class definition not found")
    pointer, listing = pointers[0]
    old = u32(data, pointer)
    end = int(listing[-1].split()[0], 16)
    if data[old] != 0x88 or data[end] != 0 or any("unknown" in r for r in listing):
        raise ValueError("Unexpected Skills screen: class code not understood")
    rows = [(int(r.split(None, 1)[0], 16), r.split(None, 1)[1].strip()) for r in listing]

    # Strings: the stock pool, then the ones it does not have.
    pool_count, pool_ptr = u32(data, old + 4), u32(data, old + 8)
    pool = [u32(data, pool_ptr + 4 * i) for i in range(pool_count)]
    names = [consts.e[i][1] if consts.e[i][0] == "s" else None for i in pool]
    added = []

    def index(text):
        if text in names:
            return names.index(text)
        if text not in added:
            added.append(text)
        return pool_count + added.index(text)

    class Code(pack.Asm):
        def reg(self, r): self.op(0xB9, r)

        def get(self, *path):  # value on the stack -> value.a.b.c
            for n in path:
                if index(n) < 256: self.op(0xAF, index(n))
                else: self.const(n); self.op(0x4E)

        def call(self, name, pop=True):  # [args.. count object] -> object.name(args)
            self.const(name); self.op(0x52)
            if pop: self.op(0x17)

        def screen(self): self.reg(1); self.get("_parent", "_parent")  # the BoxerGrowth movie

        def branch(self, op):
            self.b.append(op); self.align(); self.b += p32(0); return len(self.b) - 4

        def land(self, at): self.b[at:at + 4] = struct.pack(">i", len(self.b) - (at + 4))

        def set_register(self, r): self.b.append(0x87); self.align(); self.b += p32(r)

        def pad(self):  # balanced push + pop up to the next multiple of 4
            n = -len(self.b) % 4
            if n == 1: n = 5
            if n == 3 or n == 5: self.op(0xB5, 0); self.op(0x17); n -= 3
            if n == 2: self.op(0x59); self.op(0x17)

        def method(self, name, body):  # prototype.name = function () { r1 = this, r2 = _global }
            self.var(SKILLS_CLASS); self.get("prototype"); self.const(name)
            self.b.append(0x8E); self.align()
            header = len(self.b)
            self.b += template[:4] + p32(0) + p32(0x00040129) + template[12:16] + p32(0) + template[20:28]
            start = len(self.b); body(); self.b[header + 16:header + 20] = p32(len(self.b) - start)
            self.op(0x4F)

    def function_at(name):  # (row of the function, first row after its body)
        at = [i for i, (_, o) in enumerate(rows) if o == f"PushConstByte '{name}'" and rows[i + 1][1].startswith("function (")]
        if len(at) != 1:
            raise ValueError(f"Unexpected Skills screen: {name}")
        begin = rows[at[0] + 1][0]
        header = (begin + 4) & ~3
        return begin, header, header + 28, header + 28 + u32(data, header + 16)

    template = bytes(data[function_at("showUndoConfirmation")[1]:][:28])

    def place(name, first, *following):  # the position in `name` of the rows first, following...
        _, _, a, b = function_at(name)
        at = [p for i, (p, o) in enumerate(rows) if a <= p < b and
              [x[1] for x in rows[i:i + 1 + len(following)]] == [first, *following]]
        if len(at) != 1:
            raise ValueError(f"Unexpected Skills screen: {name}")
        return at[0]

    def if_resettable(c, body):  # if (this.venomRefund() > 0) body
        c.int_(0); c.reg(1); c.call("venomRefund", pop=False); c.int_(0); c.op(0x67); c.op(0x12)
        skip = c.branch(0x9D); body(); c.land(skip)

    def ticker(c):  # gESPNTicker.setHelpIcon(r3, OPTION_TOP, label); r3++
        def body():
            c.const(RESET_LABEL); c.const("OPTION_TOP"); c.reg(3); c.op(0xB5, 3)
            c.reg(2); c.get("gESPNTicker"); c.call("setHelpIcon")
            c.reg(3); c.op(0x50); c.set_register(3); c.op(0x17)
        if_resettable(c, body)

    def help_page(c):  # r3.push({icon: OPTION_TOP, text: label})
        def body():
            c.const("icon"); c.const("OPTION_TOP"); c.const("text"); c.const(RESET_LABEL)
            c.op(0xB5, 2); c.op(0x43); c.int_(1); c.reg(3); c.call("push")
        if_resettable(c, body)

    def button(c):  # Y without unsaved changes
        if_resettable(c, lambda: (c.int_(0), c.reg(1), c.call("venomAskReset")))

    def native(c, skill):  # ION_FNB_CREATEBOXER.GetGrowthSkillLevelInfo(boxer, skill, 1).COST
        c.int_(1); c.int_(skill); c.reg(1); c.get("m_objBoxerInfo", "BOXER_ID"); c.op(0xB5, 3)
        c.reg(2); c.get("ION_FNB_CREATEBOXER"); c.call("GetGrowthSkillLevelInfo", pop=False); c.get("COST")

    def methods(c):
        def state_is(name):  # this.m_flowState == Notification.eState[name]
            c.reg(1); c.get("m_flowState"); c.reg(2); c.get("Notification", "eState", name); c.op(0x49)

        def refund():  # XP a reset gives back; 0 in other modes, with unsaved changes or in the boost list
            # Online the title answers 0 unless the player's gym has a skill point limit.
            known = []
            for name in ("LEGACY_MODE", "ONLINE_GYMS", "ONLINE_WORLD_CHAMPIONSHIP"):
                state_is(name); known.append(c.branch(0x9D))
            c.int_(0); c.op(0x3E)
            for at in known: c.land(at)
            c.reg(1); c.get("m_useBoostOverlay"); overlay = c.branch(0x9D)
            c.int_(0); c.reg(1); c.call("changesMade", pop=False); changed = c.branch(0x9D)
            native(c, RESET_QUERY); c.op(0x3E)
            for at in (overlay, changed): c.land(at)
            c.int_(0); c.op(0x3E)

        def delegate(name):  # cafe.utility.Delegate.Create(this, this.name, name)
            c.const(name); c.reg(1); c.get(name); c.reg(1); c.op(0xB5, 3)
            c.var("cafe"); c.get("utility", "Delegate"); c.call("Create", pop=False)

        def ask():
            c.int_(0); c.const("Object"); c.op(0x40); c.set_register(3); c.op(0x17)

            def field(name, value): c.reg(3); c.const(name); value(); c.op(0x4F)
            field("strId", lambda: c.const(RESET_LABEL))

            def message():
                c.const("Reset all skills to their starting levels? You get back ")
                c.int_(0); c.reg(1); c.call("venomRefund", pop=False); c.op(0x47)
                c.const(" XP. This is saved right away and cannot be undone."); c.op(0x47)
            field("message", message)
            field("nButtons", lambda: c.op(0xB5, 2))
            field("btnLabel0", lambda: c.const(RESET_LABEL))
            field("btnLabel1", lambda: c.const("TXT_CANCEL"))
            field("callbackFunction0", lambda: delegate("venomDoReset"))
            field("defaultBtn", lambda: c.int_(1))
            c.reg(3); c.int_(1); c.reg(2); c.get("EA_ZONE", "gStdPopup"); c.call("showByObj")

        def do_reset():
            def own(name): c.int_(0); c.reg(1); c.call(name)

            def parent(name, pop=True): c.int_(0); c.screen(); c.call(name, pop)

            def copy(name, source):
                c.screen(); c.const(name); c.screen(); c.get("m_objBoxerInfo", source); c.op(0x4F)

            def bars(): c.reg(2); c.get("FN_ProgressionBars")
            native(c, RESET_COMMIT); c.int_(0); c.op(0x67); c.op(0x12); nothing = c.branch(0x9D)
            parent("initTempStats"); parent("updateBoxerInfo")  # read the boxer again
            copy("m_currentXP", "XP_AVAILABLE")
            c.screen(); c.const("m_currentXPSpent"); c.int_(0); c.op(0x4F)
            copy("m_currentSlots", "CURRENT_SLOTS")
            copy("m_currentSlotsAvailable", "SLOTS_AVAILABLE")
            c.reg(1); c.const("m_objBoxerInfo"); c.screen(); c.get("m_objBoxerInfo"); c.op(0x4F)
            c.reg(1); c.const("m_growthSkills"); parent("getSkillsData", pop=False); c.op(0x4F)
            bars(); c.const("m_initData"); c.reg(1); c.get("m_growthSkills"); c.op(0x4F)
            # for (r3 = 0; r3 < m_growthSkills.length; r3++) read again which abilities are unlocked
            c.int_(0); c.set_register(3); c.op(0x17)
            top = len(c.b)
            c.reg(3); c.reg(1); c.get("m_growthSkills", "length"); c.op(0x48); c.op(0x12); done = c.branch(0x9D)
            bars(); c.get("m_arrUnlockLevels"); c.reg(3)
            c.reg(1); c.get("m_growthSkills"); c.reg(3); c.op(0x4E); c.get("ID")
            c.reg(1); c.get("m_objBoxerInfo", "BOXER_ID"); c.op(0xB5, 2)
            c.reg(2); c.get("ION_FNB_CREATEBOXER"); c.call("GetGrowthAbilitiesBySkill", pop=False); c.op(0x4F)
            c.reg(3); c.op(0x50); c.set_register(3); c.op(0x17)
            back = c.branch(0x99); c.b[back:back + 4] = struct.pack(">i", top - (back + 4))
            c.land(done)
            # Cursor on the next level of the selected skill, not where it was before the reset.
            bars(); c.const("m_col"); bars(); c.get("m_initData")
            c.int_(0); c.reg(1); c.get("mcBody", "mcProgressionBars"); c.call("getSelectedRow", pop=False)
            c.op(0x4E); c.get("CURRENT_LEVEL"); c.op(0x50); c.op(0x4F)
            # Draw the list as after UNDO CHANGES. The game clears the green bars above a skill's level
            # only while spending is free, so say so during that.
            def bars_clip(): c.reg(1); c.get("mcBody", "mcProgressionBars")
            bars_clip(); c.const("m_freeSpendXP"); c.op(0x73); c.op(0x4F)
            own("reset")
            bars_clip(); c.const("m_freeSpendXP"); c.reg(1); c.get("m_unlimitedSpending"); c.op(0x4F)
            c.int_(0); bars_clip(); c.call("moveHighlight")
            own("updateOverallRating"); own("updateSlotInfo")
            # Save the career (as the amateur tournament does) or the online boxers; no input until that is done.
            state_is("LEGACY_MODE"); legacy = c.branch(0x9D)
            c.reg(2); c.get("SaveLoad", "eSaveGroupType", "ONLINE_BOXERS"); c.set_register(3); c.op(0x17)
            chosen = c.branch(0x99)
            c.land(legacy)
            c.reg(2); c.get("SaveLoad", "eSaveGroupType", "LEGACY"); c.set_register(3); c.op(0x17)
            c.land(chosen)
            c.screen(); c.const("m_disableInput"); c.op(0x73); c.op(0x4F)
            delegate("venomSaved"); delegate("venomSaved")
            c.int_(0); c.reg(2); c.get("gSLM"); c.call("GetLeadControllerID", pop=False)
            c.reg(3); c.op(0xB5, 4)
            c.reg(2); c.get("gSLM"); c.call("ProgressSaveFlow")
            c.land(nothing)

        def saved():
            c.screen(); c.const("m_disableInput"); c.op(0x74); c.op(0x4F)

        c.method("venomRefund", refund)
        c.method("venomAskReset", ask)
        c.method("venomDoReset", do_reset)
        c.method("venomSaved", saved)

    changes_made = ("PushRegister r1", "PushConstByte 'changesMade'", "CallMethod", "Not")
    undo = place("localEventHandler", "PushZero", "PushRegister r1", "CallNamedMethodPop 'showUndoConfirmation'")
    inserts = sorted([
        (place("updateTicker", "PushZero", *changes_made), ticker),
        (place("showHelp", "PushZero", *changes_made), help_page),
        (next(p for p, _ in rows if p > undo and p >= undo + 5), button),
        (end, methods),
    ])

    while len(data) % 8 != old % 8:
        data.append(0)
    new = len(data)
    blocks = []
    for position, emit in inserts:
        c = Code(position % 4, index)  # only the position modulo 4 matters for the alignment
        emit(c); c.pad()
        blocks.append((position, bytes(c.b)))

    def moved(position, own=True):  # stock position -> new position (own: after code put in there)
        return position - old + new + sum(len(b) for p, b in blocks if p < position or (own and p == position))

    out, at = bytearray(), old
    for position, block in blocks:
        out += data[at:position] + block
        at = position
    out += data[at:end + 1]
    for position, text in rows:  # branches across, and functions around, the new code
        if re.match(r"(Branch|BranchIfTrue|BranchIfFalse) -> ", text):
            operand = (position + 4) & ~3
            target = operand + 4 + struct.unpack_from(">i", data, operand)[0]
            o = moved(operand) - new
            out[o:o + 4] = struct.pack(">i", moved(target, own=False) - (moved(operand) + 4))
        elif text.startswith("function"):
            first = text.startswith("function1")
            header = (position + 4) & ~3
            size_at, body = header + (12 if first else 16), header + (24 if first else 28)
            size = u32(data, size_at)
            extra = sum(len(b) for p, b in blocks if body <= p < body + size)
            o = moved(size_at) - new
            out[o:o + 4] = p32(size + extra)

    # New strings, constant items and pool.
    item_count, item_ptr = u32(const, 0x18), u32(const, 0x1C)
    table = bytearray(const[item_ptr:item_ptr + item_count * 8])
    for text in added:
        table += p32(1) + p32(len(const))
        const += text.encode("latin1") + b"\0"
    while len(const) % 4:
        const.append(0)
    const[0x18:0x20] = p32(item_count + len(added)) + p32(len(const))
    const += table
    data += out
    while len(data) % 4:
        data.append(0)
    new_pool = len(data)
    for i in pool + [item_count + k for k in range(len(added))]:
        data += p32(i)
    data[new + 4:new + 12] = p32(pool_count + len(added)) + p32(new_pool)
    data[pointer:pointer + 4] = p32(new)

    # The stock code must still be there, line by line.
    check = []
    aptdis.disasm(bytes(data), aptdis.Const(bytes(const)), new, check)
    plain = lambda r: re.sub(r"(-> [0-9A-F]{6}|size=\d+|\d+ consts)", "", r.split(None, 1)[1].strip() if " " in r else r)
    kept = [plain(r) for r in check if not any(moved(p, own=False) <= int(r.split()[0], 16) < moved(p) for p, _ in blocks)]
    if any("unknown" in r for r in check) or kept != [plain(r) for r in listing]:
        raise ValueError("Skills screen code check failed")
    return bytes(data), bytes(const)


def build_skills(tools_dir, source, destination):
    sys.path.insert(0, str(tools_dir.resolve()))
    import aptdis
    import aptpatch_display as pack

    original = source.read_bytes()
    if sha256(original).hexdigest() != SKILLS_SOURCE_SHA256:
        raise ValueError("Unrecognized game archive. Select the exact stock TU2 offensivedefensive.big.")
    members, footer = pack.bigf_read(original)
    by_name = {name: member for name, member in members}
    data, const = patch_skills(pack, aptdis, pack.unrefpack(by_name["0"]), pack.unrefpack(by_name["1"]))
    for member in members:
        if member[0] in ("0", "1"):
            plain = data if member[0] == "0" else const
            member[1] = pack.refpack(plain)
            if len(member[1]) >= len(plain) or pack.unrefpack(member[1]) != plain:
                raise ValueError("APT member must fit the game's in-place decompression buffer")
    result = pack.bigf_write(members, footer)
    if pack.bigf_read(result) != (members, footer):
        raise ValueError("Archive round-trip failed")
    with destination.open("xb") as output:
        output.write(result)
    print(sha256(result).hexdigest(), destination)


def main():
    parser = ArgumentParser(description="Build the native TU2 Legacy offline XP Boosts overlay.")
    parser.add_argument("tools_dir", type=Path, help="Reborn tools/display_tab directory")
    parser.add_argument("source", type=Path, help="Stock TU2 boosts.big")
    parser.add_argument("destination", type=Path, help="New private boosts.big")
    parser.add_argument("--skills", action="store_true",
                        help="Build the Skills screen instead (offensivedefensive.big, Legacy reset skill points)")
    args = parser.parse_args()
    if args.skills:
        return build_skills(args.tools_dir, args.source, args.destination)

    sys.path.insert(0, str(args.tools_dir.resolve()))
    import aptpatch_display as pack

    original_archive = args.source.read_bytes()
    if sha256(original_archive).hexdigest() != SOURCE_SHA256:
        raise ValueError("Unrecognized game archive. Select the exact stock TU2 boosts.big.")
    members, footer = pack.bigf_read(original_archive)
    if members[0][0] != "0":
        raise ValueError("Unexpected APT member order")

    apt = bytearray(pack.unrefpack(members[0][1]))
    end = PATCH_OFFSET + len(ORIGINAL)
    if apt[PATCH_OFFSET:end] != ORIGINAL:
        raise ValueError("Unexpected Boosts.animateIn instructions")

    # Call this.initSubScreenAfterLogin() directly. Fill the remaining bytes
    # with balanced pushes and pops to retain the original function boundaries.
    replacement = bytes.fromhex("59 B9 01 B2 0E B5 00 17") + bytes.fromhex("59 17") * 7
    if len(replacement) != len(ORIGINAL):
        raise ValueError("Unexpected replacement length")
    apt[PATCH_OFFSET:end] = replacement

    compressed = pack.refpack(bytes(apt))
    if len(compressed) >= len(apt):
        raise ValueError("APT member must fit the game's in-place decompression buffer")
    members[0][1] = compressed
    result = pack.bigf_write(members, footer)
    if pack.bigf_read(result) != (members, footer):
        raise ValueError("Archive round-trip failed")

    with args.destination.open("xb") as output:
        output.write(result)
    print(sha256(result).hexdigest(), args.destination)


if __name__ == "__main__":
    main()

