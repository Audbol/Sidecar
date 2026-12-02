#pragma once

/** LIVEDAW_TESTS_SANITIZED is 1 in a sanitizer build (address or thread; CI's are Debug too).
    The sanitizers catch faults themselves, and such a build runs several times slower, so tests
    that time real-time threads allow for it. */
#if defined (__SANITIZE_ADDRESS__) || defined (__SANITIZE_THREAD__)
 #define LIVEDAW_TESTS_SANITIZED 1
#elif defined (__has_feature)
 #if __has_feature (address_sanitizer) || __has_feature (thread_sanitizer)
  #define LIVEDAW_TESTS_SANITIZED 1
 #endif
#endif
#ifndef LIVEDAW_TESTS_SANITIZED
 #define LIVEDAW_TESTS_SANITIZED 0
#endif
