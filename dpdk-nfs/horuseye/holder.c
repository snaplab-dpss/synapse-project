#include "holder.h"

#include <stddef.h>

#ifdef KLEE_VERIFICATION
struct str_field_descr holder_descrs[] = {
    {offsetof(struct Holder, flow_hash), sizeof(uint32_t), 0, "flow_hash"},
    {offsetof(struct Holder, last_packet), sizeof(uint32_t), 0, "last_packet"},
};
struct nested_field_descr holder_nests[] = {};
#endif // KLEE_VERIFICATION
