package com.fw3.transfer.viewer;

import java.io.*;
import java.net.*;
import java.nio.file.*;
import java.security.MessageDigest;
import java.util.*;
import java.util.concurrent.*;
import javax.net.ssl.*;

final class Transport {} // JNI method descriptor only

public final class FileRetryTest {
    final Path path;
    final Socket socket;
    long resumed, transferred;
    int attempts;
    Throwable failure;
    CountDownLatch bothHashing;
    boolean sequential, folder, mutate;
    long originalTime;
    int checks;
    void verifyFolderFile(int index) throws IOException {
        require(index==0);
        checks++;
        if(Files.getLastModifiedTime(path).toMillis()!=originalTime) throw new IOException("changed");
    }
    void edit() throws IOException {
        if(!mutate)return;
        mutate=false;
        try(var io=new RandomAccessFile(path.toFile(),"rw")){io.write(99);}
        Files.setLastModifiedTime(path,java.nio.file.attribute.FileTime.fromMillis(originalTime-60000));
    }
    long hashStart,hashEnd;
    final byte[] block=new byte[128*1024];
    FileRetryTest(Path path, Socket socket) throws Exception {
        this.path=path;
        this.socket=socket;
        socket.setSoTimeout(3000);
    }
    static void require(boolean ok){ if(!ok) throw new AssertionError(); }
    private native boolean payloadNative(String path,long size,boolean receiving,boolean sequential,boolean folder);
    boolean payload(String path,long size,boolean receiving) {
        return payloadNative(path,size,receiving,sequential,folder);
    }
    int read(byte[] data,int offset,int size) throws IOException {
        return socket.getInputStream().read(data,offset,size);
    }
    void write(byte[] data,int size) throws IOException {socket.getOutputStream().write(data,0,size);edit();}
    void closeSocket(Transport unused){}
    void checkpoint(){}
    void fileTimeout(int timeout){}
    void updateProgress(long offset,long bytes){resumed+=offset;transferred+=bytes;}
    byte[] prefixHash(int fd,long length) throws Exception {
        require(!sequential);
        if(bothHashing!=null){
            bothHashing.countDown();
            require(bothHashing.await(2,TimeUnit.SECONDS));
        }
        hashStart=System.nanoTime();
        var hash=MessageDigest.getInstance("SHA-256");
        try(var in=Files.newInputStream(path)){
            while(length>0){
                int count=in.read(block,0,(int)Math.min(block.length,length));
                require(count>0);
                hash.update(block,0,count);
                length-=count;
            }
        }
        byte[] result=hash.digest();
        hashEnd=System.nanoTime();
        edit();
        return result;
    }
    boolean waitForFileRetry(int attempt,Throwable problem,boolean awaiting) {
        attempts++;
        failure=problem;
        return FileRetry.delay(attempt,problem,true,false,false,awaiting)==0;
    }
    static void exercise(boolean corrupt,boolean sequential) throws Exception {
        var source=Files.createTempFile("fw3-source-",".bin");
        var target=Files.createTempFile("fw3-target-",".part");
        final int cut=160013;
        byte[] data=new byte[1048576+719];
        new Random(42).nextBytes(data);
        try(var server=new ServerSocket(0,2,InetAddress.getLoopbackAddress())){
            Files.write(source,data);
            try(var client=new Socket(server.getInetAddress(),server.getLocalPort());var peer=server.accept()){
                var rx=new FileRetryTest(target,peer);
                var writer=CompletableFuture.runAsync(()->{
                    try{
                        client.setSoTimeout(3000);
                        require(Arrays.equals(client.getInputStream().readNBytes(8),new byte[8]));
                        client.getOutputStream().write(data,0,cut);
                        client.shutdownOutput();
                    }catch(Exception ex){throw new CompletionException(ex);}
                });
                require(!rx.payload(target.toString(),data.length,true) && rx.attempts==1);
                writer.get(5,TimeUnit.SECONDS);
                require(Arrays.equals(Files.readAllBytes(target),Arrays.copyOf(data,cut)));
            }
            if(corrupt)try(var f=new RandomAccessFile(target.toFile(),"rw")){
                f.seek(cut/2);
                f.write(data[cut/2]^1);
            }
            try(var client=new Socket(server.getInetAddress(),server.getLocalPort());var peer=server.accept()){
                var rx=new FileRetryTest(target,peer);
                var tx=new FileRetryTest(source,client);
                tx.sequential=sequential;
                if(!sequential) tx.bothHashing=rx.bothHashing=new CountDownLatch(2);
                var send=CompletableFuture.supplyAsync(()->tx.payload(source.toString(),data.length,false));
                require(rx.payload(target.toString(),data.length,true));
                require(send.get(5,TimeUnit.SECONDS) && Files.mismatch(source,target)==-1);
                require(rx.resumed==(corrupt || sequential?0:cut) && tx.resumed==rx.resumed);
                require(tx.transferred==data.length-rx.resumed && tx.transferred==rx.transferred);
                System.out.printf("PASS corrupt=%b sequential=%b resumed=%d sent=%d%n",corrupt,sequential,tx.resumed,tx.transferred);
            }
        }finally{Files.deleteIfExists(target);Files.deleteIfExists(source);}
    }
    static void verifyLargePrefix() throws Exception {
        var source=Files.createTempFile("fw3-large-source-",".bin");
        var target=Files.createTempFile("fw3-large-target-",".part");
        final int size=64*1024*1024;
        final int samples=21;
        long[] elapsed=new long[samples];
        int concurrent=0;
        try(var server=new ServerSocket(0,2,InetAddress.getLoopbackAddress())){
            byte[] chunk=new byte[1024*1024];
            new Random(42).nextBytes(chunk);
            try(var out=Files.newOutputStream(source)){
                for(int i=0;i<size/chunk.length;i++) out.write(chunk);
            }
            Files.copy(source,target,StandardCopyOption.REPLACE_EXISTING);
            for(int i=-3;i<samples;++i){
                try(var client=new Socket(server.getInetAddress(),server.getLocalPort());var peer=server.accept()){
                    var rx=new FileRetryTest(target,peer);
                    var tx=new FileRetryTest(source,client);
                    long begin=System.nanoTime();
                    var sender=CompletableFuture.supplyAsync(()->tx.payload(source.toString(),size,false));
                    boolean received=rx.payload(target.toString(),size,true);
                    boolean sent=sender.get(5,TimeUnit.SECONDS);
                    if(!received || !sent) throw new AssertionError(
                        "sample="+i+" rx="+rx.failure+" tx="+tx.failure+" hash ms="+
                        (rx.hashEnd-rx.hashStart)/1e6+"/"+(tx.hashEnd-tx.hashStart)/1e6);
                    require(tx.resumed==size && rx.resumed==size && tx.transferred==0 && rx.transferred==0);
                    if(i<0) continue;
                    elapsed[i]=System.nanoTime()-begin;
                    if(tx.hashStart<rx.hashEnd && rx.hashStart<tx.hashEnd) ++concurrent;
                }
            }
            Arrays.sort(elapsed);
            System.out.printf("64MiB hash overlap=%d/%d p50=%.2f p95=%.2f ms%n",
                concurrent,samples,elapsed[samples/2]/1e6,elapsed[samples*95/100]/1e6);
            require(Files.mismatch(source,target)==-1);
        }finally{Files.deleteIfExists(target);Files.deleteIfExists(source);}
    }
    static void changedSource(boolean folder, boolean fullResume)throws Exception {
        var path=Files.createTempFile("fw3-change-",".bin");
        byte[] bytes=new byte[128*1024+17];
        Files.write(path,bytes);
        try(var server=new ServerSocket(0,2,InetAddress.getLoopbackAddress());
            var client=new Socket(server.getInetAddress(),server.getLocalPort());var peer=server.accept()){
            peer.setSoTimeout(3000);
            var tx=new FileRetryTest(path,client);
            tx.folder=folder;
            tx.originalTime=Files.getLastModifiedTime(path).toMillis();
            tx.mutate=true;
            var out=peer.getOutputStream();
            out.write(java.nio.ByteBuffer.allocate(8).order(java.nio.ByteOrder.LITTLE_ENDIAN)
                .putLong(fullResume?bytes.length:0).array());
            if(fullResume)out.write(MessageDigest.getInstance("SHA-256").digest(bytes));
            var received=CompletableFuture.supplyAsync(()->{
                try{return peer.getInputStream().readAllBytes();}
                catch(IOException e){throw new CompletionException(e);}
            });
            boolean refused=false;
            try{tx.payload(path.toString(),bytes.length,false);}
            catch(Exception failure){
                if(folder ? !"changed".equals(failure.getMessage()) :
                    !failure.getMessage().contains("원본 파일이 변경"))throw failure;
                refused=true;
            }
            client.shutdownOutput();
            require(refused && !tx.mutate && tx.attempts==0 && tx.checks==(folder?1:0));
            require(received.get(4,TimeUnit.SECONDS).length==(fullResume?0:128*1024));
            System.out.printf("PASS changed source withheld %s folder=%b%n",fullResume?"C":"tail",folder);
        }finally{Files.deleteIfExists(path);}
    }
    static void stamps()throws Exception{
        var hash=MessageDigest.getInstance("SHA-256");
        var scratch=java.nio.ByteBuffer.allocate(FolderSourceStamp.BYTES).order(java.nio.ByteOrder.LITTLE_ENDIAN);
        var a=new FolderSourceStamp(1,42,1024,5,6,7,8);
        a.update(hash,scratch);
        var digest=hash.digest();
        for(var b:List.of(new FolderSourceStamp(1,43,1024,5,6,7,8),
                          new FolderSourceStamp(1,42,1024,5,7,7,8),
                          new FolderSourceStamp(1,42,1024,5,6,7,9))){
            b.update(hash,scratch);
            require(!a.equals(b) && !Arrays.equals(digest,hash.digest()));
        }
        System.out.println("PASS same size, changed inode, modification or status timestamp");
    }
    public static void main(String[] args)throws Exception {
        System.load(new File(args[0]).getAbsolutePath());
        for(boolean rx:new boolean[]{true,false}){
            require(FileRetry.delay(0,new EOFException(),rx,false,false,false)==0);
            require(FileRetry.delay(1,null,rx,false,false,false)<0);
            require(FileRetry.delay(0,new IOException("disk"),rx,false,false,false)<0);
            require(FileRetry.delay(0,new SSLHandshakeException("TLS"),rx,false,false,false)<0);
            require(FileRetry.delay(0,new SSLPeerUnverifiedException("peer"),rx,false,false,false)<0);
            require(FileRetry.delay(0,null,rx,true,false,false)==(rx?100:750));
            require(FileRetry.delay(0,null,rx,false,true,false)==100);
            require(FileRetry.delay(0,null,rx,false,false,true)==100);
        }
        System.out.println("PASS LAN retry ceiling, TLS refusal, storage errors, relay, direct and receipt");
        stamps();
        for(boolean folder:new boolean[]{true,false}){
            changedSource(folder,false);
            changedSource(folder,true);
        }
        exercise(false,false);
        exercise(true,false);
        exercise(false,true);
        verifyLargePrefix();
    }
}
