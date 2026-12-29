package com.fw3.transfer.viewer;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.security.MessageDigest;
import java.util.HexFormat;
import java.util.List;

final class Transport {
    static byte[] hash(ByteBuffer[] buffers) throws Exception {
        var digest=MessageDigest.getInstance("SHA-256");
        for(var data:buffers)digest.update(data);
        return digest.digest();
    }
}

public class ManifestTest {
    static void check(boolean value){if(!value)throw new AssertionError();}
    static long used(){System.gc();return Runtime.getRuntime().totalMemory()-Runtime.getRuntime().freeMemory();}
    static void invalid(FolderManifest.Checkpoint action)throws Exception {
        try{action.check();}catch(IOException expected){return;}
        throw new AssertionError("expected rejection");
    }
    static void mixed()throws Exception {
        var list=new FolderManifest.Sender<String>();
        String parent=FolderManifest.childPath("","a");
        String nested=FolderManifest.childPath(parent,"b");
        String file=FolderManifest.childPath(nested,"Ω-가😀.txt");
        var stamp=new FolderSourceStamp(1,2,3,4,5,6,7);
        list.add("z","second",null,stamp);
        list.add(parent,null,null,null);
        list.add(nested,null,null,null);
        list.add(file,"first",null,stamp);
        list.add("empty",null,null,null);
        var out=list.finish("root",()->{});
        check(out.manifest().isDirect() && out.manifest().isReadOnly() && out.size()==6);
        var decoded=FolderManifest.decode(out.manifest(),6);
        check(decoded.entries().stream().map(FolderManifest.Entry::path).toList()
            .equals(List.of(parent,nested,file,"empty","z")));
        check(out.files().size()==2 && out.files().get(0).document().equals("first") &&
            out.files().get(1).document().equals("second"));
        invalid(()->FolderManifest.childPath(parent,".."));
        invalid(()->FolderManifest.childPath(parent,"a/b"));
        invalid(()->FolderManifest.childPath(parent,"\ud800"));
        invalid(()->FolderManifest.childPath("a".repeat(32766),"z"));
        var duplicates=new FolderManifest.Sender<String>();
        duplicates.add("Test",null,null,null);
        duplicates.add("test","same",null,stamp);
        invalid(()->duplicates.finish("root",()->{}));
        var cancel=new FolderManifest.Sender<String>();
        for(int i=0;i<1000;i++)cancel.add("a"+i,"doc",null,stamp);
        int[] checks={0};
        invalid(()->cancel.finish("root",()->{if(++checks[0]==4)throw new IOException("cancel");}));
        check(checks[0]==4);
        System.out.println("PASS nested UTF-8 paths, file index order, invalid and duplicate names, cancellation");
    }
    public static void main(String[] args)throws Exception {
        int count=250000;
        long base=used(),start=System.nanoTime();
        var items=new FolderManifest.Sender<String>();
        for(int i=count-1;i>=0;--i){
            String path=FolderManifest.childPath("","문서😀-transfer-file-"+i+".bin");
            String document="content://fw3/doc/"+i;
            items.add(path,document,null,new FolderSourceStamp(1,i,17,2,3,4,5));
        }
        long live=used()-base;
        var result=items.finish("root",()->{});
        long ms=(System.nanoTime()-start)/1000000;
        var out=result.manifest();
        check(result.size()==count*17L && result.files().size()==count && out.remaining()==21888922);
        var digest=MessageDigest.getInstance("SHA-256");
        digest.update(out.asReadOnlyBuffer());
        // Recorded from the unchanged 0.1.115 encoder with the same ordered input.
        check(HexFormat.of().formatHex(digest.digest()).equals(
            "a2bf9993b6bb314428f1dc217e1e51f1e12c5f7081e6111aeeb85089e7a3849d"));
        System.out.printf("PASS live=%d bytes wire=%d ms=%d%n",live,out.remaining(),ms);
        mixed();
    }
}
