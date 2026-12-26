#pragma once

enum { FLOW_NEXT_AREA, FLOW_STAGE_CLEAR, FLOW_ENDING, FLOW_CONTINUE, FLOW_TITLE };

void area_end(void);    /* $C0:1340 */
int flow_next(void);    /* $C0:010E: what follows an area ($1F03 = the next area) */
int continue_apply(void);    /* $C0:01A7: after the continue screen ($1F15 / $1F16 who goes on): 0 = the title */
