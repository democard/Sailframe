import com.android.ide.common.vectordrawable.*;
import java.io.*;
import java.nio.file.*;
import javax.imageio.ImageIO;

class Export {
    public static void main(String... unused) throws Exception {
        var xml = new ByteArrayOutputStream();
        String error = Svg2Vector.parseSvgToXml(Path.of("Sailframe.svg"), xml);
        if (!error.isBlank()) throw new IOException(error);
        String vector = xml.toString("UTF-8");
        String badge = vector.replace("128dp", "108dp")
            .replaceFirst("<path", "<group android:pivotX=\"64\" android:pivotY=\"64\" android:scaleX=\"0.57\" android:scaleY=\"0.57\">\n    <path")
            .replace("</vector>", "</group>\n</vector>");
        // Use the SVG directly as a transparent launcher drawable. Only the wordmark
        // version needs extra space around the sail in the connection screen.
        Files.writeString(Path.of("badge.xml"), vector.replace("128dp", "48dp"));
        var light = badge.replaceAll("(?s)<aapt:attr.*?</aapt:attr>", "")
                .replace("android:pathData=", "android:fillColor=\"#FFFDF5\" android:pathData=")
                .replaceFirst("#FFFDF5", "#FFAA4B")
                .replaceAll("(?s)>\\s*</path>", "/>");
        Files.writeString(Path.of("sail.xml"), light);
        for (int n : new int[]{1024,256,128,64,48,32,24,16}) {
            var log = new StringBuilder();
            var img = VdPreview.getPreviewFromVectorXml(VdPreview.TargetSize.createFromMaxDimension(n),vector,log);
            if (!log.isEmpty()) throw new IOException(log.toString());
            if (img.getWidth()!=n) throw new IOException("Incorrect output: "+img.getWidth());
            ImageIO.write(img,"png",new File(n==1024 ? "Sailframe.png" : "size-"+n+".png"));
        }
    }
}
