package org.thpsportal;

import android.net.Uri;
import android.os.ParcelFileDescriptor;

import org.libsdl.app.SDLActivity;

import java.io.File;

/**
 * The SDL activity; the engine is libmain.so (SDL3's default). The first-run screen lets the player pick a disc image with SDL's file dialog (the
 * system document picker); {@link #openDiscFd} turns the picked document into a file descriptor the native packer reads in place: no copy, no storage
 * permission.
 */
public class PortalActivity extends SDLActivity {
    /**
     * Opens {@code uri} (a content:// URI from the picker, or a plain path) read-only and hands over its file descriptor. The caller owns the descriptor
     * and closes it. Returns -1 when the document cannot be opened.
     */
    public static int openDiscFd(String uri) {
        try {
            ParcelFileDescriptor pfd;
            if (uri.startsWith("/")) {
                pfd = ParcelFileDescriptor.open(new File(uri), ParcelFileDescriptor.MODE_READ_ONLY);
            } else {
                pfd = getContext().getContentResolver().openFileDescriptor(Uri.parse(uri), "r");
            }
            return pfd == null ? -1 : pfd.detachFd();
        } catch (Exception e) {
            return -1;
        }
    }
}
