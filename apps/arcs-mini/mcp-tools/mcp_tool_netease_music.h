#pragma once

/* Resume a QR login saved before a power loss.  Call after cloud
 * authentication so the signed polling requests have network access. */
void netease_music_resume_pending_login(void);
