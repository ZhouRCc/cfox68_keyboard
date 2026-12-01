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

# 旧灯效迁移、网页分页预览、底灯模式限制与快捷键的保存互不干扰。
legacy_mode = bytes.fromhex("1f3020102f120c06")
cpu.mem_write(scratch, legacy_mode)
assert call("Settings_Save",0,scratch)
call("Lighting_Init")
token = 0x12340801
def open_lights():
    assert cmd(16,token=token)[0] == 0
    return bytearray(b"".join(cmd(17,p,token)[1] for p in range(7)))
def send_lights(snapshot, op):
    for p in range(7):
        assert cmd(18,p,token,snapshot[32*p:32*p+32])[0] == 0
    return cmd(op,token=token)[0]
live = open_lights()
assert live[:10] == bytes.fromhex("010155aaff0101204060")
live[6] = 2
count = len(writes)
assert send_lights(live,19) == 2 and send_lights(live,20) == 2
assert len(writes) == count
live[6] = 1
live[10] = 1
live[19:22] = bytes.fromhex("ff0080")  # Esc 的物理灯
assert send_lights(live,19) == 0 and len(writes) == count
assert cmd(21,token=token)[0] == 0
assert open_lights()[10] == 0
assert send_lights(live,20) == 0
call("Settings_Init")
call("Lighting_Init")
assert open_lights() == live

# 捕获 DMA 的 GRB 波形。正在传输时，修改配置不能改写旧帧。
frames = []
def transfer(timer, channel, addr, words):
    assert words == 64 + 24*74 + 1
    frames.append((addr,bytes(cpu.mem_read(addr,4*words))))
    return 0
def colors(frame):
    words = struct.unpack("<"+str(64+24*74+1)+"I",frame)
    assert words[:64] == (0,)*64 and words[-1] == 0
    bits = words[64:-1]
    assert set(bits) <= {29,59}
    return [sum((v==59)<<(23-i) for i,v in enumerate(bits[p:p+24])) for p in range(0,len(bits),24)]
hook("osMessageQueueGet",lambda *_:0)
hook("HAL_TIM_PWM_Start_DMA",transfer)
hook("HAL_TIM_PWM_Stop_DMA",lambda *_:0)
def draw(): call("_ZN6WS28126wsLoopEv",symbols["rgb"])
def finish_frame(): call("HAL_TIM_PWM_PulseFinishedCallback",symbols["htim2"])
draw()
first = colors(frames[-1][1])
assert first[0] == 0x00300a and first[1] == 0x130430 and first[-1] == 0x070212
live[2:5] = bytes([0,255,0])
assert send_lights(live,19) == 0
draw()
assert len(frames)==1 and bytes(cpu.mem_read(frames[0][0],len(frames[0][1]))) == frames[0][1]
finish_frame()
draw()
second = colors(frames[-1][1])
assert len(frames)==2 and second[0]==first[0] and second[1]==0x300000
finish_frame()
draw()
assert len(frames)==2

# 网页直发满量程白色，两组共享固件上限，旧底灯颜色再暗也可以调回全亮。
live[2:5] = live[7:10] = live[19:22] = bytes([255]*3)
assert send_lights(live,19) == 0
draw()
assert colors(frames[-1][1]) == [0x202020]*74
finish_frame()

# 解码真正的 GRB 帧。纯色和等比例混色应保留原输出；
# 中间强度按 sRGB 光强混合，滑条调暗仍要单调，所有通道受同一热上限约束。
for color, grb in [
    ("ff0000",0x003000), ("00ff00",0x300000), ("0000ff",0x000030),
    ("ffff00",0x303000), ("ff00ff",0x003030), ("4080ff",0x0a0230),
    ("8000ff",0x000a30), ("808080",0x101010), ("000000",0),
]:
    live[2:5] = live[7:10] = live[19:22] = bytes.fromhex(color)
    assert send_lights(live,19) == 0
    draw()
    assert colors(frames[-1][1]) == [grb]*74, color
    finish_frame()

# 已排队的实体快捷键保存的是自己的快照；试色不延长或污染这次保存。
call("Lighting_Hotkeys",1,100)
assert cmd(19,token=token)[0] == 5
current = open_lights()
assert current[0]==0 and current[2:5]==bytes.fromhex("55aaff")
current[0] = 1
current[2:5] = bytes.fromhex("778899")
assert send_lights(current,19)==0
count = len(writes)
call("Lighting_Hotkeys",0,2099)
assert len(writes)==count
call("Lighting_Hotkeys",0,2100)
assert len(writes)>count
call("Settings_Init")
call("Lighting_Init")
saved = open_lights()
assert saved[0]==0 and saved[2:5]==bytes.fromhex("55aaff") and saved[19:22]==bytes.fromhex("ff0080")
# 追加区满后，整理仍须保留第三类（整组及逐键灯效）和键位。
cpu.mem_write(sector+len(blank)-16,b"\x00"*16)
call("Settings_Init")
saved[0] = 1
saved[2:5] = bytes([0,0,64])
assert send_lights(saved,20) == 0
call("Settings_Init")
call("Lighting_Init")
call("Keymap_Init")
assert open_lights()==saved and cmd(2,1)[1][:30]==rows[1]
draw()
assert colors(frames[-1][1])[1] == 12
finish_frame()
saved[2:5] = bytes([0,0,255])
assert send_lights(saved,19) == 0
draw()
assert colors(frames[-1][1])[1] == 48
finish_frame()

# 模拟另一块板子只存有旧版原始 RGB，含黑色独立键和较暗的底灯。
cpu.mem_write(sector,blank)
call("Settings_Init")
old = bytearray(saved)
old[2:5], old[7:10], old[19:22] = bytes([255]*3), bytes([4,0,0]), bytes(3)
cpu.mem_write(scratch,bytes(old))
assert call("Settings_Save",2,scratch)
call("Settings_Init")
call("Lighting_Init")
uniform = open_lights()
draw()
assert colors(frames[-1][1]) == [0] + [0x202020]*67 + [0x000400]*6
finish_frame()
uniform[2:5] = uniform[7:10] = uniform[19:22] = bytes([255]*3)
assert send_lights(uniform,19) == 0
draw()
assert colors(frames[-1][1]) == [0x202020]*74
finish_frame()
uniform[2:5] = uniform[7:10] = uniform[19:22] = bytes([0,255,0])
assert send_lights(uniform,19) == 0
draw()
assert colors(frames[-1][1]) == [0x300000]*74
finish_frame()

# 关灯只改变组开关。选择底灯时的快捷键提示也不能点亮已经关闭的组。
uniform[5] = 0
assert send_lights(uniform,19) == 0
call("Lighting_Hotkeys",8,100)
tick = 650
draw()
assert colors(frames[-1][1]) == [0x300000]*68 + [0]*6
finish_frame()
uniform[0] = 0
assert send_lights(uniform,20) == 0
call("Settings_Init")
call("Lighting_Init")
assert open_lights() == uniform
draw()
assert colors(frames[-1][1]) == [0]*74
finish_frame()
uniform[0] = uniform[5] = 1
assert send_lights(uniform,19) == 0
tick = 3200
draw()
assert colors(frames[-1][1]) == [0x300000]*74
print("PASS lighting migration, invalid underglow, preview/undo/save, physical key overrides, DMA frame ownership, deferred shortcut save and compaction")
