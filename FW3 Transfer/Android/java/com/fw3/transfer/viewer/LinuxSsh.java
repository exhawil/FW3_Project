package com.fw3.transfer.viewer;

import com.jcraft.jsch.ChannelExec;
import com.jcraft.jsch.JSch;
import com.jcraft.jsch.UserInfo;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.function.Predicate;

final class LinuxSsh {
    private LinuxSsh() {}

    static String enroll(File knownHosts, String address, String account, byte[] password,
                          String viewerKey, String hostKey,
                          Predicate<String> confirmHost) throws Exception {
        if (!PeerDirectory.keyValid(viewerKey) || !PeerDirectory.keyValid(hostKey))
            throw new IOException("등록할 Linux 기기 정보를 확인하세요.");
        var client = new JSch();
        if (!knownHosts.exists() && !knownHosts.createNewFile() && !knownHosts.isFile())
            throw new IOException("SSH 호스트 정보를 저장할 수 없습니다.");
        client.setKnownHosts(knownHosts.getAbsolutePath());
        var known = client.getHostKeyRepository().getHostKey(address, null);
        boolean first = known == null || known.length == 0;
        var connection = client.getSession(account, address, 22);
        connection.setConfig("StrictHostKeyChecking", first ? "ask" : "yes");
        connection.setConfig("PreferredAuthentications", "password");
        connection.setConfig("FingerprintHash", "sha256");
        connection.setConfig("server_host_key",
            "ecdsa-sha2-nistp256,ssh-ed25519,rsa-sha2-512,rsa-sha2-256,ecdsa-sha2-nistp384,ecdsa-sha2-nistp521");
        connection.setUserInfo(new UserInfo() {
            public String getPassphrase() { return null; }
            public String getPassword() { return null; }
            public boolean promptPassword(String prompt) { return false; }
            public boolean promptPassphrase(String prompt) { return false; }
            public boolean promptYesNo(String prompt) { return first && confirmHost.test(prompt); }
            public void showMessage(String message) {}
        });
        try {
            connection.setPassword(password);
            connection.connect(12_000);
            connection.setTimeout(12_000);
            var channel = (ChannelExec)connection.openChannel("exec");
            try {
                channel.setCommand("/run/fw3-transfer-login/enroll remote-login-enroll " + viewerKey + " " + hostKey);
                channel.setInputStream(null);
                var input = channel.getInputStream();
                channel.connect(8_000);
                var result = new ByteArrayOutputStream(66);
                var end = System.nanoTime() + java.util.concurrent.TimeUnit.SECONDS.toNanos(10);
                byte[] chunk = new byte[67];
                while (true) {
                    int available = input.available();
                    if (available != 0) {
                        int count = input.read(chunk, 0, Math.min(chunk.length, available));
                        if (count > 0) result.write(chunk, 0, count);
                        if (result.size() > 66) throw new IOException("SSH 호스트 키 응답이 올바르지 않습니다.");
                    } else if (channel.isClosed()) break;
                    if (System.nanoTime() - end >= 0)
                        throw new IOException("SSH에서 호스트 키를 받는 시간이 초과되었습니다.");
                    if (available == 0) Thread.sleep(25);
                }
                if (channel.getExitStatus() != 0)
                    throw new IOException("이 SSH 계정의 FW3 기기 등록이 Linux에서 허용되지 않았거나 서버 키가 변경되었습니다.");
                String fingerprint = result.toString(StandardCharsets.US_ASCII.name()).trim();
                if (!PeerDirectory.keyValid(fingerprint)) throw new IOException("SSH 호스트 키 응답이 올바르지 않습니다.");
                return fingerprint;
            } finally {
                channel.disconnect();
            }
        } finally {
            Arrays.fill(password, (byte)0);
            connection.disconnect();
        }
    }
}
