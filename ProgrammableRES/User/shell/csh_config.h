#ifndef CSH_CONFIG_H
#define CSH_CONFIG_H

#if defined(__ARMCC_VERSION) && (__ARMCC_VERSION >= 6010050)
#ifndef __weak
#define __weak __attribute__((weak))
#endif
#endif

#define CONFIG_CSH_DEBUG              0
#define CONFIG_CSH_DFTROW             25
#define CONFIG_CSH_DFTCOL             80
#define CONFIG_CSH_HISTORY            1
#define CONFIG_CSH_COMPLETION         1
#define CONFIG_CSH_MAX_COMPLETION     24
#define CONFIG_CSH_PROMPTEDIT         1
#define CONFIG_CSH_PROMPTSEG          7
#define CONFIG_CSH_REFRESH_PROMPT     1
#define CONFIG_CSH_XTERM              0
#define CONFIG_CSH_NEWLINE            "\r\n"
#define CONFIG_CSH_SPACE              4
#define CONFIG_CSH_NOBLOCK            1
#define CONFIG_CSH_LNBUFF_STATIC      1
#define CONFIG_CSH_LNBUFF_SIZE        128
#define CONFIG_CSH_MULTI_THREAD       0
#define CONFIG_CSH_MAXLEN_PATH        64
#define CONFIG_CSH_MAXSEG_PATH        8
#define CONFIG_CSH_MAX_USER           1
#define CONFIG_CSH_MAX_ARG            8
#define CONFIG_CSH_SYMTAB             1
#define CONFIG_CSH_USER_CALLBACK      1
#define CONFIG_CSH_SIGNAL_HANDLER     0
#define CONFIG_CSH_PRINT_BUFFER_SIZE  256
#define CONFIG_CSH_HELP               ""

/* CherrySH checks this password as ordinary plain text. */
#define SHELL_PASSWORD                "12345678"

#endif
