package local.phonemirror.viewer;

import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.security.cert.CertificateException;
import java.security.cert.X509Certificate;
import java.util.HexFormat;

import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.TrustManager;
import javax.net.ssl.X509TrustManager;

final class CastWire {
    static final class ConnectionError extends IOException {
        ConnectionError(String message, Throwable cause) { super(message, cause); }
    }

    private static final long QUALITY_HELLO = 0x504D510100000000L;
    static final long QUALITY_OK = 0x504D510200000000L;
    static final long QUALITY_REJECTED = 0x504D510300000000L;
    private static final long QUALITY_UHD = 0x504D510400000000L;
    static final long QUALITY_FALLBACK = 0x504D510500000000L;
    private static final long QUALITY_CODEC_CHOICE = 0x504D510600000000L;
    private static final long QUALITY_EXTENDED_FPS = 0x504D510700000000L;
    static final long QUALITY_FPS_FALLBACK = 0x504D510800000000L;
    static final long HEVC_CONFIG = 1;

    record Quality(int revision, int edge, int fps, int bitrate, boolean preferHevc) {
        static final Quality DEFAULT = new Quality(0, 1280, 60, 4_000_000, false);

        boolean supportedRange() {
            if (edge > 2400) return preferHevc && (edge == 2560 || edge == 3840) &&
                    (fps == 30 || fps == 45 || fps == 60 || fps == 90) &&
                    bitrate >= 2_000_000 && bitrate <= 40_000_000;
            return edge >= 720 && edge <= 2400 && ((fps >= 30 && fps <= 60) || fps == 90) &&
                    bitrate >= 2_000_000 && bitrate <= 16_000_000;
        }

        Quality defaultFrameRate() {
            int baseline = edge > 2400 ? 30 : 60;
            return fps > baseline ? new Quality(revision, edge, baseline, bitrate, preferHevc) : this;
        }

        boolean sameEncoding(Quality other) {
            return edge == other.edge && fps == other.fps && bitrate == other.bitrate && preferHevc == other.preferHevc;
        }
    }

    record Session(SSLSocket channel, DataInputStream input, DataOutputStream output) implements AutoCloseable {
        Quality readQuality() throws IOException {
            int command = input.readInt();
            boolean hevc = switch (command) {
                case 0x504d5131 -> false; // PMQ1: standard AVC
                case 0x504d5132, 0x504d5133 -> true; // PMQ2: UHD HEVC; PMQ3: standard HEVC
                default -> throw new IOException("Unknown cast command");
            };
            return new Quality(input.readInt(), input.readUnsignedShort(), input.readUnsignedShort(), input.readInt(), hevc);
        }

        void announceQuality() throws IOException {
            // Announce capabilities before the legacy hello, which starts quality commands.
            packet(output, 5, QUALITY_UHD, new byte[0]);
            packet(output, 5, QUALITY_CODEC_CHOICE, new byte[0]);
            packet(output, 5, QUALITY_EXTENDED_FPS, new byte[0]);
            packet(output, 5, QUALITY_HELLO, new byte[0]);
        }

        void ackQuality(Quality quality, long result) throws IOException {
            packet(output, 5, result | Integer.toUnsignedLong(quality.revision()), new byte[0]);
        }

        @Override public void close() throws IOException { channel.close(); }
    }

    static Session connect(Socket raw, String target, String pairing) throws ConnectionError {
        String[] address = target.split(":");
        byte[] pin = HexFormat.of().parseHex(ReceiverIdentity.PUBLIC_KEY_SHA256);
        byte[] token = pairing.getBytes(StandardCharsets.US_ASCII);
        try {
            int port = Integer.parseInt(address[1]);
            SSLContext context = SSLContext.getInstance("TLS");
            context.init(null, new TrustManager[] {new X509TrustManager() {
                @Override public X509Certificate[] getAcceptedIssuers() { return new X509Certificate[0]; }
                @Override public void checkClientTrusted(X509Certificate[] chain, String auth) throws CertificateException {
                    throw new CertificateException("Client certificate unavailable");
                }
                @Override public void checkServerTrusted(X509Certificate[] chain, String auth) throws CertificateException {
                    if (chain.length == 0) throw new CertificateException("Certificate unavailable");
                    try {
                        chain[0].checkValidity();
                        byte[] hash = MessageDigest.getInstance("SHA-256").digest(chain[0].getPublicKey().getEncoded());
                        if (!MessageDigest.isEqual(pin, hash)) {
                            throw new CertificateException("Receiver identity mismatch");
                        }
                    } catch (GeneralSecurityException error) { throw new CertificateException(error); }
                }
            }}, null);
            raw.connect(new InetSocketAddress(address[0], port), 4000);
            raw.setTcpNoDelay(true);
            SSLSocket channel = (SSLSocket) context.getSocketFactory().createSocket(raw, address[0], port, true);
            try {
                channel.setSoTimeout(5000);
                channel.startHandshake();
                DataOutputStream output = new DataOutputStream(channel.getOutputStream());
                output.write(token);
                output.flush();
                DataInputStream input = new DataInputStream(channel.getInputStream());
                if (input.read() != 1) {
                    throw new ConnectionError("配对未通过。请核对电脑上的 6 位数字，稍后再试。", null);
                }
                channel.setSoTimeout(0);
                return new Session(channel, input, output);
            } catch (IOException error) {
                channel.close();
                throw error;
            }
        } catch (ConnectionError error) {
            throw error;
        } catch (GeneralSecurityException | IOException | IllegalArgumentException error) {
            throw new ConnectionError("无法连接。请检查电脑接收端、地址和配对码，然后重试。", error);
        }
    }

    static void packet(DataOutputStream output, int type, long timestamp, byte[] data) throws IOException {
        ByteBuffer header = ByteBuffer.allocate(13);
        header.putInt(data.length).putLong(timestamp).put((byte) type);
        output.write(header.array());
        output.write(data);
        output.flush();
    }

    static void keepalive(DataOutputStream output) throws IOException {
        packet(output, 5, 0, new byte[0]);
    }
}
