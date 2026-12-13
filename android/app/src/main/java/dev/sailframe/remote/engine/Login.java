package dev.sailframe.remote.engine;

/** A single explicit connection request, using either a new password or a device-bound token. */
public final class Login {
    final String password, sealed;
    final boolean remember;

    private Login(String password, String sealed, boolean remember) {
        this.password = password;
        this.sealed = sealed;
        this.remember = remember;
    }

    public static Login entered(String password, boolean remember) {
        return new Login(password, "", remember);
    }

    public static Login saved(String sealed) {
        return new Login("", sealed, true);
    }

    boolean valid() {
        return !sealed.isEmpty() || (password != null && !password.isEmpty()
                && password.indexOf('\0') < 0 && password.length() <= 256);
    }
}
