package com.fw3.transfer.viewer;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.BitSet;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.security.MessageDigest;
import java.util.Arrays;

public final class FolderWindowTest {
    private int calls,offsets;
    private BitSet existing;
    void checkpoint(){}
    long resumed,received;
    void updateProgress(long offset,long bytes){resumed+=offset;received+=bytes;}
    void closeSocket(Transport unused){}
    byte[] prepareFolder(byte[] name, byte[] digest, java.nio.ByteBuffer listing, long size, String peer){
        require(listing.isDirect() && listing.remaining()==4 && peer.equals("peer"));
        return existing.toByteArray();
    }
    private final List<Integer> changes = new ArrayList<>();
    private native void transfer(int count);
    static void require(boolean ok) { if (!ok) throw new AssertionError(); }
    private native void payload(int n,String root);
    private ByteArrayInputStream stream;
    private ByteArrayOutputStream wire;
    private final java.util.ArrayDeque<File> hashes=new java.util.ArrayDeque<>();
    byte[] prefixHash(int fd,long length) throws Exception {
        byte[] data=Files.readAllBytes(hashes.remove().toPath());
        require(data.length==length);
        return MessageDigest.getInstance("SHA-256").digest(data);
    }
    int read(byte[] buffer,int start,int length) {return stream.read(buffer,start,Math.min(2,length));}
    void write(byte[] data,int size) {
        if(wire!=null){wire.write(data,0,size);return;}
        int i=0;
        if(calls++==0) {require(data[0]=='M'); i=1;}
        require((size-i)%8==0 && size-i<=32*8);
        while(i<size){
            long expected=existing.get(offsets)?offsets+1:0;
            for(int b=0;b<8;++b)require(data[i++]==(byte)(expected >>> (8*b)));
            ++offsets;
        }
    }
    void fileTimeout(int ms){changes.add(ms);}
    void run(int n,boolean first){
        existing=new BitSet();
        if(!first)existing.set(0,n);
        transfer(n);
        require(offsets==n && calls==(first?1+Math.max(0,n-32+15)/16:n+1));
        require(changes.equals(n==0?List.of(8000,20000):List.of(20000,8000,20000)));
        if(n==257 || n==250000)System.out.printf("fresh=%s count=%d writes=%d timeoutChanges=%d%n",first,n,calls,changes.size());
    }
    void mixedPayload() throws Exception {
        var root=Files.createTempDirectory("fw3-window-");
        try {
            var source=new ByteArrayOutputStream();
            var expected=new ByteArrayOutputStream();
            expected.write('M');
            final int n=100;
            for(int i=0;i<n;i++){
                byte[] data={(byte)i,1,2,3};
                int length=i==5?2:i==32?4:i==33?1:0;
                expected.write(length);
                expected.write(new byte[7]);
                if(length>0 || i==67){
                    var path=root.resolve(i+".part");
                    var prefix=Arrays.copyOf(data,length);
                    if(i==33)prefix[0]=0;
                    Files.write(path,prefix);
                    if(length>0){
                        hashes.add(path.toFile());
                        expected.write(MessageDigest.getInstance("SHA-256").digest(prefix));
                        source.write(i==33?'R':'C');
                        if(i==33)length=0;
                    }
                }
                source.write(data,length,4-length);
            }
            existing=ReceiveStaging.existingParts(root.toFile(),n,()->{});
            wire=new ByteArrayOutputStream();
            stream=new ByteArrayInputStream(source.toByteArray());
            payload(n,root.toString());
            require(stream.available()==0 && hashes.isEmpty() && resumed==6 && received==394);
            require(Arrays.equals(expected.toByteArray(),wire.toByteArray()));
            for(int i=0;i<n;i++)require(Arrays.equals(Files.readAllBytes(root.resolve(i+".part")),new byte[]{(byte)i,1,2,3}));
            System.out.println("PASS 100 actual staging files, fragmented payload, exact offsets and SHA-256, restart and resume");
        } finally {
            try(var items=Files.newDirectoryStream(root)){for(var item:items)Files.deleteIfExists(item);}
            Files.delete(root);
        }
    }
    public static void main(String[] args) throws Exception {
        FolderCommitTest.run();
        System.load(new File(args[0]).getAbsolutePath());
        new FolderWindowTest().mixedPayload();
        for(int n:new int[]{0,1,15,16,17,31,32,33,47,48,49,257,250000}){
            new FolderWindowTest().run(n,true);
            new FolderWindowTest().run(n,false);
        }
        for(int n:new int[]{33,257,250000}){
            var test=new FolderWindowTest();
            test.existing=new BitSet();
            for(int index:new int[]{0,1,7,8,31,32,64,127,n-1})if(index<n)test.existing.set(index);
            test.transfer(n);
            require(test.offsets==n && test.calls<n);
            System.out.printf("PASS mixed count=%d writes=%d prior=%d%n",n,test.calls,n+1);
        }
        var root=Files.createTempDirectory("fw3-folder-");
        var tree=root.resolve("stage").toFile();
        var file=new File(tree,"0.part");
        try{
            require(ReceiveStaging.existingParts(tree,257,()->{}).isEmpty());
            ReceiveStaging.preparePart(file,true);
            Files.writeString(file.toPath(),"keep");
            for(String name:List.of("7.part","8.part","256.part","257.part","09.part","bad.part","1234567890.part"))
                Files.createFile(tree.toPath().resolve(name));
            var present=ReceiveStaging.existingParts(tree,257,()->{});
            require(present.cardinality()==4 && present.get(0) && present.get(7) && present.get(8) && present.get(256));
            try{ReceiveStaging.existingParts(tree,257,()->{throw new IOException("cancel");});throw new AssertionError();}
            catch(IOException expected){require("cancel".equals(expected.getMessage()));}
            var late=new File(tree,"4.part");
            Files.writeString(late.toPath(),"keep");
            try{ReceiveStaging.preparePart(late,!present.get(4));throw new AssertionError();}
            catch(IOException expected){require(Files.readString(late.toPath()).equals("keep"));}
            try{ReceiveStaging.preparePart(file,true);throw new AssertionError();}
            catch(IOException expected){}
            require(!ReceiveStaging.prepareTree(tree));
            ReceiveStaging.preparePart(file,false);
            require(Files.readString(file.toPath()).equals("keep"));
            try{ReceiveStaging.prepareTree(file);throw new AssertionError();}
            catch(IOException expected){}
            try{ReceiveStaging.preparePart(tree,false);throw new AssertionError();}
            catch(IOException expected){}
        } finally {
            try(var items=Files.newDirectoryStream(tree.toPath())){for(var item:items)Files.deleteIfExists(item);}
            Files.deleteIfExists(tree.toPath());
            Files.delete(root);
        }
        System.out.println("PASS JNI window boundaries, byte order, timeout changes, fresh and resumed staging");
    }
}
