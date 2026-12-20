/*
 * Lunivect Platform - native macOS Cocoa multi-format MIME clipboard (RFC-0026 §3, KI-404).
 * SPDX-License-Identifier: MIT
 *
 * Compiled with -fno-objc-arc (manual reference counting). Writes all MIME formats eagerly onto
 * [NSPasteboard generalPasteboard] via NSPasteboardItem setData:forType:, avoiding SDL3's lazy
 * Cocoa_PasteboardDataProvider (which can dangle after lnv_platform_destroy) and SDL3's
 * single-text userdata cast specialization. Payloads persist across lnv_platform_destroy and
 * process exit. Reads (get_data / has_format) continue to query NSPasteboard via SDL3.
 */
#include "platform_internal.h"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#if defined(__APPLE__) && defined(TARGET_OS_OSX) && TARGET_OS_OSX

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <string.h>

/* Resolve a canonical MIME string to an autoreleased macOS UTI / NSPasteboardType matching SDL3. */
static NSString *lnv_cocoa_clip_uti_for_mime_(const char *canon, bool prefer_plain_text_uti)
{
    NSString *nsMime;
    if (canon == NULL || canon[0] == '\0') return nil;
    if (strcmp(canon, "text/plain") == 0) {
        if (prefer_plain_text_uti) {
            if (@available(macOS 11.0, *)) {
                return UTTypePlainText.identifier;
            }
            return @"public.plain-text";
        }
        return NSPasteboardTypeString;
    }
    if (lnv_platform_mime_is_plain_utf8_(canon)) {
        return NSPasteboardTypeString;
    }
    nsMime = [NSString stringWithUTF8String:canon];
    if (nsMime == nil) return nil;
    if (@available(macOS 11.0, *)) {
        UTType *ut = [UTType typeWithMIMEType:nsMime];
        if (ut == nil) {
            ut = [UTType typeWithTag:nsMime tagClass:UTTagClassMIMEType conformingToType:nil];
        }
        if (ut != nil && ut.identifier != nil) {
            return ut.identifier;
        }
    }
    return nsMime;
}

LnvResult lnv_cocoa_clipboard_set_data_(LnvPlatform *p, const LnvClipboardItem *items, uint32_t count)
{
    LnvResult result = LNV_OK;
    @autoreleasepool {
        NSPasteboard *pasteboard = [NSPasteboard generalPasteboard];
        NSPasteboardItem *newItem;
        bool has_plain_no_charset = false;
        bool has_plain_utf8 = false;
        uint32_t i;

        if (pasteboard == nil) {
            return lnv_platform_fail_(p, LNV_ERR_IO,
                                      "lnv_platform_clipboard_set_data: [NSPasteboard generalPasteboard] returned nil");
        }
        for (i = 0u; i < count; ++i) {
            char canon[LNV_CLIPBOARD_MAX_MIME_LEN + 1u];
            if (lnv_platform_mime_canonicalize_(items[i].mime_type, canon, NULL)) {
                if (strcmp(canon, "text/plain") == 0) has_plain_no_charset = true;
                else if (lnv_platform_mime_is_plain_utf8_(canon)) has_plain_utf8 = true;
            }
        }

        newItem = [[NSPasteboardItem alloc] init];
        if (newItem == nil) {
            return lnv_platform_fail_(p, LNV_ERR_OUT_OF_MEMORY,
                                      "lnv_platform_clipboard_set_data: failed to allocate NSPasteboardItem");
        }

        for (i = 0u; i < count; ++i) {
            char canon[LNV_CLIPBOARD_MAX_MIME_LEN + 1u];
            NSString *uti;
            NSData *nsData;
            BOOL ok;

            (void)lnv_platform_mime_canonicalize_(items[i].mime_type, canon, NULL);
            uti = lnv_cocoa_clip_uti_for_mime_(canon, has_plain_utf8);
            if (uti == nil) {
                [newItem release];
                return lnv_platform_fail_(p, LNV_ERR_IO,
                                          "lnv_platform_clipboard_set_data: failed to map MIME '%s' to UTI",
                                          canon);
            }
            nsData = (items[i].size > 0u)
                         ? [NSData dataWithBytes:items[i].data length:(NSUInteger)items[i].size]
                         : [NSData data];
            if (nsData == nil) {
                [newItem release];
                return lnv_platform_fail_(p, LNV_ERR_OUT_OF_MEMORY,
                                          "lnv_platform_clipboard_set_data: failed to allocate NSData");
            }
            ok = [newItem setData:nsData forType:uti];
            if (!ok) {
                [newItem release];
                return lnv_platform_fail_(p, LNV_ERR_IO,
                                          "lnv_platform_clipboard_set_data: NSPasteboardItem setData:forType: failed for '%s'",
                                          canon);
            }
            /* Ensure SDL3 Cocoa_GetClipboardData("text/plain") and Cocoa_GetClipboardData("text/plain;charset=utf-8")
             * both resolve immediately even when the caller provided only one of the two aliases. */
            if (lnv_platform_mime_is_plain_utf8_(canon) &&
                !(strcmp(canon, "text/plain") == 0 && has_plain_utf8) &&
                !(strcmp(canon, "text/plain") != 0 && has_plain_no_charset)) {
                NSString *plainUti = lnv_cocoa_clip_uti_for_mime_("text/plain", true);
                if (plainUti != nil && ![plainUti isEqualToString:uti]) {
                    (void)[newItem setData:nsData forType:plainUti];
                }
            }
        }

        [pasteboard clearContents];
        if (![pasteboard writeObjects:@[newItem]]) {
            result = lnv_platform_fail_(p, LNV_ERR_IO,
                                        "lnv_platform_clipboard_set_data: NSPasteboard writeObjects: failed");
        }
        [newItem release];
    }
    return result;
}

LnvResult lnv_cocoa_clipboard_list_formats_(LnvPlatform *p, LnvStrBuf *out_nul_separated, uint32_t *out_count)
{
    LnvResult result = LNV_OK;
    *out_count = 0u;
    @autoreleasepool {
        NSPasteboard *pasteboard = [NSPasteboard generalPasteboard];
        LnvClipListBuilder_ b;
        NSArray<NSPasteboardItem *> *pbItems;
        if (pasteboard == nil) {
            return lnv_platform_fail_(p, LNV_ERR_IO,
                                      "lnv_platform_clipboard_list_formats: [NSPasteboard generalPasteboard] returned nil");
        }
        lnv_platform_clip_list_init_(&b, out_nul_separated);
        pbItems = [pasteboard pasteboardItems];
        for (NSPasteboardItem *item in pbItems) {
            NSArray<NSPasteboardType> *types = [item types];
            for (NSPasteboardType type in types) {
                if ([type isEqualToString:NSPasteboardTypeString]) {
                    result = lnv_platform_clip_list_add_(&b, "text/plain;charset=utf-8");
                    if (result == LNV_OK) result = lnv_platform_clip_list_add_(&b, "text/plain");
                } else {
                    const char *typeUtf8 = [type UTF8String];
                    if (@available(macOS 11.0, *)) {
                        UTType *ut = [UTType typeWithIdentifier:type];
                        NSString *mime = (ut != nil) ? [ut preferredMIMEType] : nil;
                        if (mime != nil) {
                            const char *mimeUtf8 = [mime UTF8String];
                            if (mimeUtf8 != NULL) {
                                result = lnv_platform_clip_list_add_(&b, mimeUtf8);
                                if (result == LNV_OK && strcmp(mimeUtf8, "text/plain") == 0) {
                                    result = lnv_platform_clip_list_add_(&b, "text/plain;charset=utf-8");
                                }
                            }
                        }
                    }
                    if (result == LNV_OK && typeUtf8 != NULL && strchr(typeUtf8, '/') != NULL) {
                        result = lnv_platform_clip_list_add_(&b, typeUtf8);
                    }
                }
                if (result != LNV_OK) {
                    return lnv_platform_fail_(p, result, "lnv_platform_clipboard_list_formats: out of memory");
                }
            }
        }
        *out_count = b.count;
    }
    return result;
}

LnvResult lnv_cocoa_clipboard_clear_(LnvPlatform *p)
{
    @autoreleasepool {
        NSPasteboard *pasteboard = [NSPasteboard generalPasteboard];
        if (pasteboard == nil) {
            return lnv_platform_fail_(p, LNV_ERR_IO,
                                      "lnv_platform_clipboard_clear: [NSPasteboard generalPasteboard] returned nil");
        }
        [pasteboard clearContents];
    }
    return LNV_OK;
}

#endif /* __APPLE__ && TARGET_OS_OSX */
