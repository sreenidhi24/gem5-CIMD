#ifndef __SIM_CIM_VTOP_HH__
#define __SIM_CIM_VTOP_HH__

#include "mem/page_table.hh"
#include "sim/process.hh"
#include "sim/syscall_emul.hh"

namespace gem5
{

/**
 * Syscall 501: returns the physical address behind the virtual address
 * `vaddr`, or -EFAULT if it is not mapped.
 */
template <class OS>
SyscallReturn
cimVtoPFunc(SyscallDesc *desc, ThreadContext *tc, VPtr<> vaddr)
{
    Addr paddr;
    if (!tc->getProcessPtr()->pTable->translate(vaddr.addr(), paddr))
        return -EFAULT;
    return paddr;
}

} // namespace gem5

#endif // __SIM_CIM_VTOP_HH__
