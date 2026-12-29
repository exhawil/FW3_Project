package com.fw3.home;

import android.graphics.Bitmap;
import android.graphics.ColorSpace;
import android.hardware.HardwareBuffer;
import android.os.Process;
import java.io.*;
import java.lang.reflect.Method;

// Short-lived Android 15 shell adapter. Only send OS-provided task snapshots
// to the launcher UID. Nothing is saved to shared storage.
public final class Preview {
    public static void main(String[] args) throws Exception {
        try { run(args); } catch(Exception e){e.printStackTrace();}
    }
    private static void run(String[] args) throws Exception {
        if(Process.myUid()!=2000)return;
        Object service=Class.forName("android.app.ActivityTaskManager").getMethod("getService").invoke(null);
        Class<?> api=Class.forName("android.app.IActivityTaskManager");
        Method get=api.getMethod("getTaskSnapshot",int.class,boolean.class);
        java.lang.Process writer=new ProcessBuilder("/system/bin/content","write","--uri",
            "content://com.fw3.home.preview/"+args[0]).redirectErrorStream(true).start();
        try(DataOutputStream out=new DataOutputStream(writer.getOutputStream())){
            for(int i=1;i<args.length;i++)try{
                int id=Integer.parseInt(args[i]);
                Object snap=get.invoke(service,id,true);
                if(snap==null)snap=get.invoke(service,id,false);
                if(snap==null)continue;
                Class<?> type=snap.getClass();
                if(!(Boolean)type.getMethod("isRealSnapshot").invoke(snap))continue;
                try(HardwareBuffer buffer=(HardwareBuffer)type.getMethod("getHardwareBuffer").invoke(snap)){
                    if(buffer==null)continue;
                    ColorSpace space=(ColorSpace)type.getMethod("getColorSpace").invoke(snap);
                    Bitmap src=Bitmap.wrapHardwareBuffer(buffer,space);
                    if(src==null)continue;
                    Bitmap cpu=src.copy(Bitmap.Config.ARGB_8888,false);
                    src.recycle();
                    src=cpu;
                    float scale=Math.min(1f,840f/Math.max(src.getWidth(),src.getHeight()));
                    Bitmap small=Bitmap.createScaledBitmap(src,Math.max(1,Math.round(src.getWidth()*scale)),Math.max(1,Math.round(src.getHeight()*scale)),true);
                    ByteArrayOutputStream bytes=new ByteArrayOutputStream();
                    small.compress(Bitmap.CompressFormat.JPEG,87,bytes);
                    small.recycle();
                    src.recycle();
                    out.writeInt(id);
                    out.writeInt(bytes.size());
                    bytes.writeTo(out);
                    out.flush();
                }
            }catch(ReflectiveOperationException|RuntimeException ignored){}
        }finally{
            BufferedReader r=new BufferedReader(new InputStreamReader(writer.getInputStream()));
            String line;
            while((line=r.readLine())!=null)System.err.println(line);
            writer.waitFor();
        }
    }
}
