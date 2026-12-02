# Assignment 7: Faulty Device Analysis

This documents what happens when we run an intentionally faulty device
driver in Linux. 

The device driver performs the following:
- On a write, it attempts to write to address 0 (causing a null pointer dereference)
- On a read, it attempts to write beyond the allocated space of a buffer on stack (causing a stack overflow)

## Output Analysis: Write

The output of writing to the device driver (causing a null pointer dereference) looks like this:

```
# echo "Hello world" > /dev/faulty
Unable to handle kernel NULL pointer dereference at virtual address 0000000000000000
Mem abort info:
  ESR = 0x0000000096000045
  EC = 0x25: DABT (current EL), IL = 32 bits
  SET = 0, FnV = 0
  EA = 0, S1PTW = 0
  FSC = 0x05: level 1 translation fault
Data abort info:
  ISV = 0, ISS = 0x00000045
  CM = 0, WnR = 1
user pgtable: 4k pages, 39-bit VAs, pgdp=0000000041dea000
[0000000000000000] pgd=0000000000000000, p4d=0000000000000000, pud=0000000000000000
Internal error: Oops: 0000000096000045 [#1] SMP
Modules linked in: hello(O) sleepy(O) silly(O) seq(O) jit(O) jiq(O) complete(O) faulty(O) scull(O)
CPU: 0 PID: 206 Comm: sh Tainted: G        W  O       6.1.44 #1
Hardware name: linux,dummy-virt (DT)
pstate: 80000005 (Nzcv daif -PAN -UAO -TCO -DIT -SSBS BTYPE=--)
pc : faulty_write+0x10/0x20 [faulty]
lr : vfs_write+0xc8/0x390
sp : ffffffc008db3d20
x29: ffffffc008db3d80 x28: ffffff8001b9ea00 x27: 0000000000000000
x26: 0000000000000000 x25: 0000000000000000 x24: 0000000000000000
x23: 000000000000000c x22: 000000000000000c x21: ffffffc008db3dc0
x20: 000000555702f9d0 x19: ffffff8001b80300 x18: 0000000000000000
x17: 0000000000000000 x16: 0000000000000000 x15: 0000000000000000
x14: 0000000000000000 x13: 0000000000000000 x12: 0000000000000000
x11: 0000000000000000 x10: 0000000000000000 x9 : 0000000000000000
x8 : 0000000000000000 x7 : 0000000000000000 x6 : 0000000000000000
x5 : 0000000000000001 x4 : ffffffc000787000 x3 : ffffffc008db3dc0
x2 : 000000000000000c x1 : 0000000000000000 x0 : 0000000000000000
Call trace:
 faulty_write+0x10/0x20 [faulty]
 ksys_write+0x74/0x110
 __arm64_sys_write+0x1c/0x30
 invoke_syscall+0x54/0x130
 el0_svc_common.constprop.0+0x44/0xf0
 do_el0_svc+0x2c/0xc0
 el0_svc+0x2c/0x90
 el0t_64_sync_handler+0xf4/0x120
 el0t_64_sync+0x18c/0x190
Code: d2800001 d2800000 d503233f d50323bf (b900003f) 
---[ end trace 0000000000000000 ]---

Welcome to Buildroot
buildroot login: 
```

The oops output provides us details of the CPU's registers at the time the fault occurred,
including the program counter (PC). It shows that it was at address with an offset 
of 0x10 into the `faulty_write` function.

If we do an object dump of the faulty object file, we can confirm which instruction 
triggered the fault:
```
$ buildroot/output/host/aarch64-buildroot-linux-gnu/bin/objdump buildroot/output/target/lib/modules/6.1.44/extra/faulty.ko -S
...
0000000000000000 <faulty_write>:
   0:   d2800001        mov     x1, #0x0                        // #0
   4:   d2800000        mov     x0, #0x0                        // #0
   8:   d503233f        paciasp
   c:   d50323bf        autiasp
  10:   b900003f        str     wzr, [x1]
  14:   d65f03c0        ret
...
```

We can see that the value 0 is stored into x1, then the `str` instruction at address 0x10
tries to load the value at that address into register `wzr`.

After the fault, the system seemed to have done a soft reset (i.e. lets us log in again,
but not a complete boot up of loading modules, etc).


## Output Analysis: Read

The output of a read operation (stack overflow) looks like this:

```
# read < /dev/faulty
Kernel panic - not syncing: stack-protector: Kernel stack is corrupted in: faulty_read+0xd4/0xf40 [faulty]
Kernel Offset: disabled
CPU features: 0x00000,00c00080,0000420b
Memory Limit: none
---[ end Kernel panic - not syncing: stack-protector: Kernel stack is corrupted in: faulty_read+0xd4/0xf40 [faulty] ]---
```

Here we get a lot less information than from the null dereference. It tells us the stack
was detected at `faulty_read+0xd4`, which lands up being the end of the function epilogue,
where the kernel calls the stack checker:

```
...
184:   7206003f        tst     w1, #0x4000000
188:   54fffca0        b.eq    11c <faulty_read+0x5c>  // b.none
18c:   17ffffe2        b       114 <faulty_read+0x54>
190:   94000000        bl      0 <__stack_chk_fail>
```

In this case, the kernel also did not even do a soft reboot. It was "frozen" and
one had to shut down QEMU.

