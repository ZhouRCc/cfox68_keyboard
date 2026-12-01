"""在项目根目录运行：python tests/keymap_firmware.py。需要 Debug ELF、unicorn 和 pyelftools。"""
from pathlib import Path
import struct
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC

# 运行真实编译产物，只替换 Flash 外设和 USB/GPIO 的物理收发。
cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
cpu.mem_map(0x08000000, 0x40000)
cpu.mem_map(0x20000000, 0x20000)
with Path("build/Debug/firewarm-keyboard.elf").open("rb") as file:
    elf = ELFFile(file)
    symbols = {s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()}
    for segment in elf.iter_segments():
        if segment["p_type"] == "PT_LOAD" and segment["p_filesz"]:
            cpu.mem_write(segment["p_vaddr"], segment.data())
    # USB 栈在 EP0 的 data OUT 回调里读取当前 setup 包。
    for cu in elf.get_dwarf_info().iter_CUs():
        found = False
        for die in cu.iter_DIEs():
            if die.attributes.get("DW_AT_name") and die.attributes["DW_AT_name"].value == b"_USBD_HandleTypeDef":
                fields = {child.attributes["DW_AT_name"].value: child.attributes["DW_AT_data_member_location"].value
                          for child in die.iter_children() if "DW_AT_data_member_location" in child.attributes}
                if b"request" in fields:
                    found = True
                    break
        if found:
            break

regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
stop = 0x0801fff0
def call(name, *args):
    for reg, value in zip(regs, args):
        cpu.reg_write(reg, value)
    cpu.reg_write(UC_ARM_REG_SP, 0x2001fff0)
    cpu.reg_write(UC_ARM_REG_LR, stop | 1)
    cpu.emu_start(symbols[name] | 1, stop, count=20000000)
    assert cpu.reg_read(UC_ARM_REG_PC) == stop, name
    return cpu.reg_read(regs[0])

def hook(name, fn):
    def run(uc, pc, size, context):
        ret = fn(*(uc.reg_read(reg) for reg in regs))
        uc.reg_write(regs[0], ret or 0)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
    pc = symbols[name] & ~1
    cpu.hook_add(UC_HOOK_CODE, run, begin=pc, end=pc)

sector = 0x08020000
blank = b"\xff" * 0x20000
scratch = 0x20011000
legacy = bytes.fromhex("1f3015001f302000")
cpu.mem_write(sector, legacy + blank[len(legacy):])
erases = []
writes = []
fail_commit = False
def erase(*_):
    erases.append(1)
    cpu.mem_write(sector, blank)
    return 1
def program(offset, addr, length, _):
    data = bytes(cpu.mem_read(addr, length))
    assert offset + length <= len(blank) and offset % 4 == length % 4 == 0
    assert cpu.mem_read(sector+offset, length) == bytes([255])*length
    writes.append(offset)
    if fail_commit and data == struct.pack("<I", 0x53415645):
        return 0
    cpu.mem_write(sector+offset, data)
    return 1
hook("FlashDrv_Erase", erase)
hook("FlashDrv_Program", program)
call("Settings_Init")
call("Keymap_Init")
assert not writes and call("Settings_Read", 0, scratch)
assert bytes(cpu.mem_read(scratch, 8)) == legacy

# 真正的 USB 类 setup / EP0 收包 / Flash 任务 / EP0 应答链。
device = symbols["hUsbDeviceFS"]
cpu.mem_write(device + fields[b"dev_state"], b"\x03")
replies, pending_usb, endpoints = [], [], []
hook("USBD_LL_OpenEP", lambda dev, ep, *_: endpoints.append(ep))
hook("USBD_CtlSendData", lambda d, p, n, _: replies.append(bytes(cpu.mem_read(p, n))))
hook("USBD_CtlPrepareRx", lambda d, p, n, _: cpu.mem_write(p, pending_usb[-1]))
hook("USBD_LL_GetRxDataSize", lambda *_: 40)
assert call("USBD_HID_Init", device, 0) == 0
assert endpoints == [0x81, 0x82, 0x83]
def setup(typ, req, value, index, length):
    addr = device + fields[b"request"]
    cpu.mem_write(addr, struct.pack("<BBHHH", typ,req,value,index,length))
    assert call("USBD_HID_Setup", device, addr) == 0
for interface, expected in [(0,63),(1,60),(2,21)]:
    setup(0x81, 6, 0x2200, interface, 255)
    assert len(replies[-1]) == expected
seq = 0
def cmd(op, row=0, token=0, data=b""):
    global seq
    seq = (seq+1) % 256
    pending_usb.append((struct.pack("<BBBBI",op,seq,0,row,token)+data).ljust(40,b"\0"))
    setup(0x21,9,0x0300,2,40)
    call("HID_ConfigRx", device)
    call("Keymap_Poll")
    setup(0xa1,1,0x0300,2,40)
    assert replies[-1][:2] == bytes([op,seq])
    return replies[-1][2], replies[-1][8:]
assert cmd(1)[1][:8] == b"CF68\x01\x02\x05\x0f"
factory = [cmd(7,i)[1][:30] for i in range(10)]
rows = [bytearray(row) for row in factory]
rows[1][2:4] = bytes([0x17,0x05])  # Q 改为 Ctrl+Alt+T
def upload(persist):
    token = 0x12345678
    assert cmd(3,token=token)[0] == 0
    for i, row in enumerate(rows):
        assert cmd(4,i,token,row)[0] == 0
    return cmd(6 if persist else 5,token=token)[0]

assert cmd(3,token=17)[0] == 0 and cmd(5,token=17)[0] == 3
assert upload(False) == 0 and not writes
assert cmd(2,1)[1][:30] == rows[1]
# 按下和释放 Q，检查实际键盘报告的修饰字节和主键。
keyboard = symbols["keyboard"]
call("_ZN7KeyScanC1Ev", keyboard)
col_pins = struct.unpack("<15H", bytes(cpu.mem_read(symbols["col_pins"],30)))
col_ports = struct.unpack("<15I", bytes(cpu.mem_read(symbols["col_ports"],60)))
cols = list(zip(col_ports,col_pins))
row_pin = struct.unpack("<H", bytes(cpu.mem_read(symbols["row_pins"]+2,2)))[0]
row_port = struct.unpack("<I", bytes(cpu.mem_read(symbols["row_ports"]+4,4)))[0]
active_col = None
def drive(port, pin, level, _):
    global active_col
    active_col = cols.index((port,pin)) if level else None
reports = []
hook("HAL_GPIO_WritePin",drive)
hook("HAL_GPIO_ReadPin",lambda port,pin,*_: int(pressed and active_col==1 and (port,pin)==(row_port,row_pin)))
hook("delay_us", lambda *_:0)
hook("HAL_GetTick", lambda *_:tick)
hook("osKernelGetTickCount", lambda *_:tick)
hook("USBD_HID_SendReport", lambda dev,p,n,_: reports.append(bytes(cpu.mem_read(p,n))))
hook("USBD_HID_SendMediaReport", lambda *_:0)
hook("_ZN7KeyScan10update_msgEv", lambda *_:0)
for tick,pressed in [(0, True),(9, True),(10, False),(19,False)]:
    call("_ZN7KeyScanclEv", keyboard)
assert reports == [bytes(8),bytes.fromhex("0500170000000000"),bytes.fromhex("0500170000000000"),bytes(8)]
call("Keymap_Init")
assert cmd(2,1)[1][:30] == factory[1]
assert upload(True) == 0 and not erases
before = len(writes)
assert upload(True) == 0 and len(writes) == before
call("Settings_Init")
call("Keymap_Init")
assert cmd(2,1)[1][:30] == rows[1]

# 模拟末字未提交便掉电，旧记录依然有效；随后写满扇区并整理。
def light(value):
    cpu.mem_write(scratch,struct.pack("<II",value,value))
    return call("Settings_Save",0,scratch)
assert light(100)
fail_commit = True
assert not light(101)
fail_commit = False
call("Settings_Init")
assert call("Settings_Read",0,scratch)
assert bytes(cpu.mem_read(scratch,8)) == struct.pack("<II",100,100)
assert light(102) and not erases
# 一组真实有效记录填满尾部，保留之前写入的键位记录。
last = writes[-3]
record = bytes(cpu.mem_read(sector+last,32))
remaining = (len(blank)-last-32)//32
cpu.mem_write(sector+last+32,record*remaining)
call("Settings_Init")
assert light(103) and len(erases) == 1
call("Settings_Init")
call("Keymap_Init")
assert cmd(2,1)[1][:30] == rows[1]
assert call("Settings_Read",0,scratch)
assert bytes(cpu.mem_read(scratch,8)) == struct.pack("<II",103,103)
print("PASS HID descriptors and Feature Reports, combo press/release, RAM-only apply, saved restart, legacy lighting, interrupted append and full-sector compaction")
