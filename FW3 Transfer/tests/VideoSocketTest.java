package com.fw3.transfer.viewer;

import java.net.InetAddress;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.security.SecureRandom;
import java.util.Arrays;
import java.util.concurrent.*;

public final class VideoSocketTest {
    static native int receive(VideoDatagrams lane, long sequence, byte[] output, int slots);

    static void require(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    static void dropFirst(DatagramSocket hop, int source, int destination) throws Exception {
        var first = new DatagramPacket(new byte[1200],1200);
        var retry = new DatagramPacket(new byte[1200],1200);
        hop.receive(first);
        hop.receive(retry);
        require(first.getPort()==source && retry.getPort()==source && first.getLength()==1184 &&
                retry.getLength()==1184 && Arrays.equals(first.getData(),retry.getData()));
        retry.setPort(destination);
        hop.send(retry);
    }

    static void encoderEvents(VideoDatagrams host, VideoDatagrams viewer) throws Exception {
        var queue = new EncoderEvents<String>(host);
        var event = new EncoderEvents.Event<String>();
        var worker = Executors.newSingleThreadExecutor();
        try {
            queue.offer(-2,0,0,0,0,"format");
            require(queue.next(event,2000) && event.format.equals("format"));
            var began = new CountDownLatch(1);
            var frame = worker.submit(() -> {
                began.countDown();
                require(queue.next(event,2000));
                return event.index;
            });
            require(began.await(1,TimeUnit.SECONDS));
            Thread.sleep(80);
            require(!frame.isDone());
            queue.offer(9,13,700,123456,4,null);
            require(frame.get(1,TimeUnit.SECONDS)==9 && event.offset==13 && event.size==700 &&
                    event.presentationTimeUs==123456 && event.flags==4 && event.format==null);
            for (int i=0;i<10000;++i) {
                queue.offer(i,0,0,i,0,null);
                require(queue.next(event,100) && event.index==i);
            }
            if(host!=null) {
                var feedback = worker.submit(() -> {
                    while (!host.needsKeyFrame()) queue.next(event,2000);
                    return true;
                });
                Thread.sleep(40);
                viewer.request(1);
                require(feedback.get(1,TimeUnit.SECONDS));
                var data=ByteBuffer.allocateDirect(1168).order(ByteOrder.LITTLE_ENDIAN);
                require(host.sendFrame(new byte[400],0,400,true));
                require(viewer.read(data,500)>0 && viewer.read(data,500)>0);
                for(int i=0;i<2;++i) {
                    final long until=System.nanoTime()+1_000_000_000L;
                    while (viewer.read(data,0)==0) {
                        require(System.nanoTime()<until);
                        require(!queue.next(event,500));
                        require(!host.needsKeyFrame());
                    }
                    require(data.get(14)==6);
                }
            }
            var start=System.nanoTime();
            int returns=0;
            do {
                require(!queue.next(event,250));
                ++returns;
            } while(System.nanoTime()-start<200_000_000L);
            require(returns<=2);
            var changed=worker.submit(() -> queue.next(event,2000));
            Thread.sleep(40);
            queue.signal();
            require(!changed.get(1,TimeUnit.SECONDS));
            var stop=worker.submit(() -> {
                try { while (!queue.next(event,2000)) {} }
                catch(java.io.IOException expected) { return true; }
                return false;
            });
            Thread.sleep(40);
            queue.close();
            require(stop.get(1,TimeUnit.SECONDS));
            var full=new EncoderEvents<String>(host);
            for(int i=0;i<65;++i)full.offer(i,0,0,0,0,null);
            try { full.next(event,0); throw new AssertionError(); } catch(java.io.IOException expected) {}
            System.out.printf("PASS encoder %s, frame, ordered slots, signal, close, overflow, idle returns=%d%n",
                    host==null?"stream":"datagram repair",returns);
        } finally { queue.close(); worker.shutdownNow(); }
    }

    public static void main(String[] args) throws Exception {
        System.load(new java.io.File(args[0]).getAbsolutePath());
        var address = InetAddress.getByName("127.0.0.1");
        var key = new byte[32];
        new SecureRandom().nextBytes(key);
        encoderEvents(null,null);
        try (var host = new VideoDatagrams(address,0,key);
             var viewer = new VideoDatagrams(address,0,key)) {
            require(viewer.announce(address,host.port()) && host.accept() && viewer.confirm());
            var packet = ByteBuffer.allocateDirect(1168);
            require(viewer.read(packet,500)==1168);
            encoderEvents(host,viewer);
        }
        new SecureRandom().nextBytes(key);
        try (var hop = new DatagramSocket(0,address);
             var host = new VideoDatagrams(address,0,key);
             var client = new VideoDatagrams(address,0,key)) {
            hop.setSoTimeout(1000);
            require(client.announce(address,hop.getLocalPort()));
            dropFirst(hop,client.port(),host.port());
            require(host.accept());
            dropFirst(hop,host.port(),client.port());
            require(client.confirm());
            System.out.println("PASS loss of first UDP probe in both directions");
        }
        new SecureRandom().nextBytes(key);
        try (var host = new VideoDatagrams(address,0,key);
             var viewer = new VideoDatagrams(address,0,key)) {
            require(viewer.announce(address,host.port()) && host.accept() && viewer.confirm());
            var packet = ByteBuffer.allocateDirect(1168).order(ByteOrder.LITTLE_ENDIAN);
            require(viewer.read(packet,500)==1168 && packet.get(14)==3);
            require(host.sendFrame(new byte[501],0,501,false));
            require(viewer.read(packet,500)==517);
            long begin=System.nanoTime();
            for (int i=0;i<2;++i) {
                int length;
                do {
                    require(System.nanoTime()-begin<1_000_000_000L);
                    host.awaitEncoder(500);
                    require(!host.needsKeyFrame());
                    length=viewer.read(packet,0);
                } while(length==0);
                long elapsed=(System.nanoTime()-begin)/1000000;
                require(length==16 && packet.get(14)==6 && packet.getLong(0)==1);
                System.out.printf("checkpoint %d at %dms%n",i+1,elapsed);
            }
            viewer.repair(1,0xffff);
            require(!host.needsKeyFrame() && viewer.read(packet,500)==517);
            require(!host.needsKeyFrame() && viewer.read(packet,10)==0);
            require(host.sendFrame(new byte[502],0,502,false));
            while(viewer.read(packet,0)>0) {}
            Thread.sleep(150);
            require(!host.needsKeyFrame() && viewer.read(packet,500)==16 && packet.getLong(0)==2);
            require(!host.needsKeyFrame() && viewer.read(packet,10)==0);
            System.out.println("PASS bounded idle checkpoints, cached replay and late wake");
            require(host.sendFrame(new byte[503],0,503,false));
            while(viewer.read(packet,0)>0) {}
            viewer.repair(2,0xffff);
            require(!host.needsKeyFrame() && viewer.read(packet,500)==518 && packet.getLong(0)==2);
            require(!host.needsKeyFrame() && viewer.read(packet,10)==0);
            System.out.println("PASS cached predecessor replay");
        }
        new SecureRandom().nextBytes(key);
        var pool = Executors.newSingleThreadExecutor();
        try (var host = new VideoDatagrams(address, 0, key);
             var second = new VideoDatagrams(address, host.port(), key);
             var viewer = new VideoDatagrams(address, 0, key)) {
            require(second.port()!=0 && second.port()!=host.port());
            require(viewer.announce(address, host.port()) && host.accept() && viewer.confirm());
            var packet = ByteBuffer.allocateDirect(1168).order(ByteOrder.LITTLE_ENDIAN);
            // The repeated authenticated reply is not a video frame.
            require(viewer.read(packet, 500)==1168 && packet.get(14)==3 && packet.getLong(0)==1);
            require(viewer.read(packet, 0) == 0 && viewer.read(packet, 5) == 0);
            require(!host.needsKeyFrame());
            var frame = new byte[166667];
            new SecureRandom().nextBytes(frame);
            var samples = new long[200];
            for (int i=0; i<100; ++i) {
                require(host.sendFrame(frame, 0, 1152, false));
                require(viewer.read(packet, 500)==1168);
            }
            int dropped = 0;
            long sent = 100;
            var result = new byte[frame.length];
            for (int size : new int[]{1, 1152, 1153, 2304, 8*1152, 8*1152+1}) {
                require(host.sendFrame(frame, 0, size, false));
                require(host.sendFrame(frame, 0, 777, false));
                byte[] exact = new byte[size], next = new byte[777];
                require(receive(viewer, ++sent, exact, 8) > 0 && Arrays.equals(exact, Arrays.copyOf(frame,size)));
                require(receive(viewer, ++sent, next, 8) == 1 && Arrays.equals(next, Arrays.copyOf(frame,777)));
            }
            System.out.println("PASS queued full and short frame boundaries");
            for (int slots : new int[]{1,8,8,1}) {
                long calls = 0;
                dropped = 0;
                for (int f = 1; f <= 220;) {
                    final long sequence = ++sent;
                    frame[(int)(sequence % frame.length)]++;
                    long start = System.nanoTime();
                    var received = pool.submit(() -> {
                        int count = receive(viewer,sequence,result,slots);
                        if (count < 0 || (count > 0 && !Arrays.equals(result,frame)))
                            throw new AssertionError("JNI video read "+count+" frame "+sequence);
                        return count;
                    });
                    if (!host.sendFrame(frame, 0, frame.length, false)) {
                        // Explicitly end the incomplete frame and check the production recovery signal.
                        host.checkpoint();
                        require(received.get(3, TimeUnit.SECONDS)==0 && host.needsKeyFrame());
                        System.out.printf("sender aborted frame %d after %d us%n", sequence, (System.nanoTime()-start)/1000);
                        require(++dropped <= 5);
                        if (viewer.read(packet, 0) != 0)
                            require(packet.get(14)==6 && packet.getLong(0)==sequence);
                        continue;
                    }
                    int count = received.get(3, TimeUnit.SECONDS);
                    require(count > 0 && count <= 145);
                    if (f > 20) calls += count;
                    if (f > 20) samples[f - 21] = System.nanoTime() - start;
                    ++f;
                }
                Arrays.sort(samples);
                System.out.printf("verified 200 frames, p50=%d p95=%d p99=%d us%n",
                        samples[100]/1000, samples[190]/1000, samples[198]/1000);
                System.out.printf("slots=%d JNI reads=%d aborted=%d%n", slots,calls,dropped);
                require(slots == 1 ? calls == 29000 : calls < 29000);
            }
            viewer.repair(sent, 3);
            require(!host.needsKeyFrame());
            require(viewer.read(packet, 500) == 1168 && packet.getShort(12) == 3);
            require(viewer.read(packet, 5) == 0);
            viewer.repair(sent, 0xffff);
            require(host.needsKeyFrame());
            require(!host.needsKeyFrame());
            System.out.println("PASS immediate key frame request for oversized final frame");
            var blocked = pool.submit(() -> {
                try { viewer.read(packet, -1); }
                catch (java.io.IOException | java.nio.channels.ClosedSelectorException expected) {}
                return true;
            });
            viewer.close();
            require(blocked.get(1, TimeUnit.SECONDS));
            System.out.println("PASS timeout, repair, close");
        } finally {
            pool.shutdownNow();
        }
    }
}
