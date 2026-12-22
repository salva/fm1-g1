/* Host button commands advance the clock; exercise exact elapsed values
 * directly in the same compiled Forth policy used by project_input. */
#include <assert.h>
#include <stdint.h>
#include "../../core/forth/policy.h"

int main(void)
{
    for (unsigned action = 1; action <= 3; ++action) {
        assert(policy_confirm(action, 3000, 0) == action);
        assert(policy_confirm(action, 3001, 0) == 0);
        assert(policy_confirm(action, UINT32_MAX, 0) == 0);
        assert(policy_confirm(action, 3000, 1) == 0);
    }
    return 0;
}
