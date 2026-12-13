#include "wc_wordbook.h"

/*
 * Demo wordbook used until the real wordbook storage and BLE sync are ready.
 * Keeping the strings in Flash lets the UI and state machine be tested on the
 * real panel without a filesystem.
 */
static const wc_word_t m_demo_words[] =
{
    { "abandon",       "/əˈbændən/",            "v. 放弃；抛弃" },
    { "ability",       "/əˈbɪləti/",            "n. 能力；才能" },
    { "absorb",        "/əbˈzɔːb/",             "v. 吸收；理解" },
    { "access",        "/ˈækses/",              "n. 访问；通道" },
    { "achieve",       "/əˈtʃiːv/",             "v. 实现；达到" },
    { "communication", "/kəˌmjuːnɪˈkeɪʃn/",     "n. 交流；沟通" },
    { "environment",   "/ɪnˈvaɪrənmənt/",       "n. 环境；自然环境" },
    { "advocate",      "/ˈædvəkeɪt/",           "v. 提倡；拥护" },
};

const wc_wordbook_t wc_demo_book =
{
    .title = "Demo",
    .words = m_demo_words,
    .count = (uint16_t)(sizeof(m_demo_words) / sizeof(m_demo_words[0])),
};
